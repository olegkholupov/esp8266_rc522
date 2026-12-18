#include "rfid.h"
#include "wire.h"
#include "simulator.h"
#include <chrono>
#include <cstring>
#include <new>
#include <thread>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdio>
#else
#include <fcntl.h>
#include <termios.h>
#include <unistd.h>
#include <cerrno>
#endif

using namespace std::chrono;
struct rfid_reader {
    parser rx{}, device{};
    simulator sim{};
    reply response{};
    uint16_t sequence{}, command{};
    int result = RFID_TIMEOUT;
    uint8_t payload[116]{};
    unsigned expected{};
    uint8_t last_page{};
    bool legacy{};
#ifdef _WIN32
    HANDLE fd = INVALID_HANDLE_VALUE;
    ~rfid_reader() { if (fd != INVALID_HANDLE_VALUE) CloseHandle(fd); }
    bool connect(const char *port) {
        char path[64];
        if (std::strncmp(port,"COM",3) || !port[3] ||
            std::strspn(port+3,"0123456789") != std::strlen(port+3) ||
            std::strlen(port) > 16) return false;
        std::snprintf(path,sizeof path,"\\\\.\\%s",port);
        fd = CreateFileA(path,GENERIC_READ | GENERIC_WRITE,0,nullptr,OPEN_EXISTING,0,nullptr);
        if (fd == INVALID_HANDLE_VALUE) return false;
        DCB d{};
        d.DCBlength = sizeof d;
        d.BaudRate = 115200;
        d.fBinary = TRUE;
        d.ByteSize = 8;
        COMMTIMEOUTS timeouts{MAXDWORD,0,0,0,250};
        return SetCommState(fd,&d) && SetCommTimeouts(fd,&timeouts);
    }
    int transfer(bool sending, uint8_t *buf, unsigned size) {
        DWORD n = 0;
        BOOL ok = sending ? WriteFile(fd,buf,size,&n,nullptr)
                          : ReadFile(fd,buf,size,&n,nullptr);
        return ok ? static_cast<int>(n) : -1;
    }
#else
    int fd = -1;
    ~rfid_reader() { if (fd >= 0) close(fd); }
    bool connect(const char *port) {
        fd = open(port,O_RDWR | O_NOCTTY | O_NONBLOCK);
        termios t{};
        if (fd < 0 || tcgetattr(fd,&t)) return false;
        cfmakeraw(&t);
        t.c_cflag = CS8 | CLOCAL | CREAD;
        return !cfsetspeed(&t,B115200) && !tcsetattr(fd,TCSANOW,&t);
    }
    int transfer(bool sending, uint8_t *buf, unsigned size) {
        auto n = sending ? write(fd,buf,size) : read(fd,buf,size);
        if (n < 0 && (errno == EAGAIN || errno == EINTR)) return 0;
        return static_cast<int>(n);
    }
#endif
    static void accept(void *ctx, const uint8_t *f) {
        auto &r = *static_cast<rfid_reader*>(ctx);
        if (get16(f+4) != r.sequence || get16(f+6) != r.command) return;
        auto len = get16(f+8);
        if (f[3] == ERROR_RESPONSE && len >= 2) {
            auto code=get16(f+10);
            r.result = code>=0x100 ? int(code) : int(RFID_DEVICE);
        }
        else if (f[3] != RESPONSE || len != r.expected || len > sizeof r.payload)
            r.result = RFID_PROTOCOL;
        else {
            if (len) std::memcpy(r.payload,f+10,len);
            r.result = RFID_OK;
        }
    }
    int request(uint16_t cmd, unsigned length = 0, const uint8_t *args=nullptr, unsigned nbytes=0) {
        if (cmd==CARD_SCAN || cmd==READER_RESET || cmd==T2_INFO) last_page=0;
        if (nbytes>116 || length>116) return RFID_INVALID;
        expected = length;
        if (++sequence == 0) ++sequence;
        command = cmd;
        result = RFID_TIMEOUT;
        uint8_t buf[128];
        struct ClearFrame {
            volatile uint8_t *p;
            ~ClearFrame() { for (unsigned i=0;i<128;++i) p[i]=0; }
        } clear{buf};
        unsigned size = encode(buf,0,sequence,cmd,args,nbytes);
        if (!size) return RFID_INVALID;
        auto start = steady_clock::now();
        unsigned sent = 0;
        response.size = 0;
        while (result == RFID_TIMEOUT) {
            auto elapsed = duration_cast<milliseconds>(steady_clock::now()-start).count();
            if (elapsed >= 1000) break;
            auto now = static_cast<uint32_t>(duration_cast<milliseconds>(
                steady_clock::now().time_since_epoch()).count());
            int n;
            if (response.simulated) {
                for (unsigned i=0; i<size; ++i) feed(&device,buf[i],now,dispatch,&response);
                simulate_run(&sim,&response);
                if (!response.size || response.size > sizeof buf) return RFID_PROTOCOL;
                n = static_cast<int>(response.size);
                std::memcpy(buf,response.bytes,n);
            } else if (sent < size) {
                n = transfer(true,buf+sent,size-sent);
                if (n < 0) return RFID_IO;
                sent += n;
                if (!n) std::this_thread::sleep_for(milliseconds(1));
                continue;
            } else {
                n = transfer(false,buf,sizeof buf);
                if (n < 0) return RFID_IO;
                if (!n) std::this_thread::sleep_for(milliseconds(1));
            }
            for (int i=0; i<n; ++i) feed(&rx,buf[i],now,accept,this);
            if (response.simulated) break;
        }
        return result;
    }
};

int32_t rfid_open(const char *port, rfid_handle *out) {
    if (!out) return RFID_INVALID;
    *out = nullptr;
    if (!port || !*port) return RFID_INVALID;
    auto r = new (std::nothrow) rfid_reader{};
    if (!r) return RFID_IO;
    r->response.simulated = simulate_open(&r->sim,&r->response,port);
    if (!r->response.simulated && !r->connect(port)) {
        delete r;
        return RFID_IO;
    }
    *out = r;
    return RFID_OK;
}
void rfid_close(rfid_handle h) { delete h; }
int32_t rfid_ping(rfid_handle h) {
    return h ? h->request(PING) : RFID_INVALID;
}
int32_t rfid_get_info_v1(rfid_handle h, rfid_info_v1 *info) {
    if (!h || !info) return RFID_INVALID;
    auto status = h->request(DEVICE_INFO,5);
    if (!status) std::memcpy(info,h->payload,5);
    return status;
}

static uint32_t read32(const uint8_t *p) {
    return get16(p) | (uint32_t(get16(p+2)) << 16);
}
int32_t rfid_sim_cut_after(rfid_handle h,int32_t bytes) {
    if (!h || !h->response.simulated || bytes<0 || bytes>260) return RFID_INVALID;
    h->sim.budget=bytes;
    return 0;
}
int32_t rfid_sim_corrupt_slot(rfid_handle h,uint8_t slot) {
    if (!h || !h->response.simulated || slot>2) return RFID_INVALID;
    h->sim.flash[slot*4096+16]^=1;
    return 0;
}
int32_t rfid_factory_provision_v1(rfid_handle h,uint32_t chip,const rfid_identity_v1 *value) {
    if (!h || !value) return RFID_INVALID;
    uint8_t raw[4+sizeof(*value)];
    for (int i=0;i<4;i++) raw[i]=uint8_t(chip>>(8*i));
    std::memcpy(raw+4,value,sizeof *value);
    return h->request(FACTORY_PROVISION,0,raw,sizeof raw);
}
int32_t rfid_config_get_v1(rfid_handle h,rfid_config_v1 *v) {
    if (!h || !v) return RFID_INVALID;
    int rc=h->request(CFG_GET,sizeof *v);
    if (!rc) std::memcpy(v,h->payload,sizeof *v);
    return rc;
}
int32_t rfid_config_validate_v1(rfid_handle h,const rfid_config_v1 *v) {
    return h && v ? h->request(CFG_VALIDATE,0,reinterpret_cast<const uint8_t *>(v),sizeof *v) : RFID_INVALID;
}
int32_t rfid_config_apply_v1(rfid_handle h,const rfid_config_v1 *v) {
    return h && v ? h->request(CFG_APPLY,0,reinterpret_cast<const uint8_t *>(v),sizeof *v) : RFID_INVALID;
}
int32_t rfid_factory_get_v1(rfid_handle h,rfid_factory_v1 *v) {
    if (!h || !v) return RFID_INVALID;
    int rc=h->request(FACTORY_GET,sizeof *v);
    if (!rc) std::memcpy(v,h->payload,sizeof *v);
    return rc;
}
int32_t rfid_config_status_v1(rfid_handle h,rfid_npart_v1 *v) {
    if (!h || !v) return RFID_INVALID;
    int rc=h->request(CFG_STATUS,sizeof *v);
    if (!rc) std::memcpy(v,h->payload,sizeof *v);
    if (!rc) v->generation=read32(h->payload);
    return rc;
}
int32_t rfid_config_save(rfid_handle h) { return h ? h->request(CFG_SAVE) : RFID_INVALID; }
int32_t rfid_config_reload(rfid_handle h) { return h ? h->request(CFG_RELOAD) : RFID_INVALID; }
int32_t rfid_config_reset(rfid_handle h) { return h ? h->request(CFG_RESET) : RFID_INVALID; }
int32_t rfid_reboot(rfid_handle h) { return h ? h->request(CFG_REBOOT) : RFID_INVALID; }
int32_t rfid_get_board_v1(rfid_handle h, rfid_board_v1 *value) {
    if (!h || !value) return RFID_INVALID;
    int status = h->request(BOARD_INFO,18);
    if (status) return status;
    const auto p = h->payload;
    value->id = get16(p);
    std::memcpy(value->name,p+2,15);
    value->name[15] = 0;
    return RFID_OK;
}
int32_t rfid_get_hardware_v1(rfid_handle h, rfid_hardware_v1 *value) {
    if (!h || !value) return RFID_INVALID;
    int status = h->request(HARDWARE_CONFIG,9);
    if (status) return status;
    const auto p = h->payload;
    static_assert(sizeof(*value) == 9);
    std::memcpy(value,p,9);
    return RFID_OK;
}
int32_t rfid_get_chip_v1(rfid_handle h, rfid_chip_v1 *value) {
    if (!h || !value) return RFID_INVALID;
    int status = h->request(CHIP_INFO,4);
    if (status) return status;
    const auto p = h->payload;
    value->id = read32(p);
    return RFID_OK;
}
int32_t rfid_get_flash_v1(rfid_handle h, rfid_flash_v1 *value) {
    if (!h || !value) return RFID_INVALID;
    int status = h->request(FLASH_INFO,6);
    if (status) return status;
    const auto p = h->payload;
    *value = {read32(p),p[4],p[5]};
    return RFID_OK;
}

int32_t rfid_reset(rfid_handle h, uint8_t *version) {
    if (!h || !version) return RFID_INVALID;
    int status=h->request(READER_RESET,1);
    if (!status) *version=h->payload[0];
    return status;
}

int32_t rfid_scan_v1(rfid_handle h, rfid_card_v1 *card) {
    if (!h || !card) return RFID_INVALID;
    int status=h->request(CARD_SCAN,14);
    if (status) return status;
    auto length=h->payload[3];
    if (length!=4 && length!=7 && length!=10) return RFID_PROTOCOL;
    static_assert(sizeof(*card)==14);
    std::memcpy(card,h->payload,14);
    return RFID_OK;
}

int32_t rfid_classic_auth(rfid_handle h, uint8_t block, uint8_t type, const uint8_t key[6]) {
    if (!h || !key || (type!=RFID_KEY_A && type!=RFID_KEY_B)) return RFID_INVALID;
    uint8_t args[8]={block,type};
    std::memcpy(args+2,key,6);
    int status=h->request(CLASSIC_AUTH,0,args,sizeof args);
    for (volatile uint8_t &v : args) v=0;
    return status;
}

static int32_t value_request(rfid_handle h, uint16_t cmd, uint8_t block, int32_t amount) {
    if (!h) return RFID_INVALID;
    if (!classic_data_block(block)) return RFID_DENIED;
    uint8_t args[5]={block};
    for (unsigned i=0;i<4;i++) args[i+1]=uint8_t(uint32_t(amount)>>(8*i));
    return h->request(cmd,0,args,cmd==CLASSIC_INCREMENT || cmd==CLASSIC_DECREMENT ? 5 : 1);
}

int32_t rfid_classic_increment(rfid_handle h, uint8_t block, int32_t amount) {
    return value_request(h,CLASSIC_INCREMENT,block,amount);
}
int32_t rfid_classic_decrement(rfid_handle h, uint8_t block, int32_t amount) {
    return value_request(h,CLASSIC_DECREMENT,block,amount);
}
int32_t rfid_classic_restore(rfid_handle h, uint8_t block) {
    return value_request(h,CLASSIC_RESTORE,block,0);
}
int32_t rfid_classic_transfer(rfid_handle h, uint8_t block) {
    return value_request(h,CLASSIC_TRANSFER,block,0);
}

int32_t rfid_classic_write(rfid_handle h, uint8_t block, const uint8_t data[16]) {
    if (!h || !data) return RFID_INVALID;
    if (!classic_data_block(block)) return RFID_DENIED;
    uint8_t args[17]={block};
    std::memcpy(args+1,data,16);
    return h->request(CLASSIC_WRITE,0,args,sizeof args);
}

int32_t rfid_classic_read(rfid_handle h, uint8_t block, uint8_t data[16]) {
    if (!h || !data) return RFID_INVALID;
    int status=h->request(CLASSIC_READ,16,&block,1);
    if (!status) std::memcpy(data,h->payload,16);
    return status;
}

int32_t rfid_classic_dump_v1(rfid_handle h, uint8_t type, const uint8_t key[6], rfid_dump_v1 *dump) {
    if (!h || !key || !dump || (type!=RFID_KEY_A && type!=RFID_KEY_B)) return RFID_INVALID;
    *dump={};
    for (auto &s : dump->status) s=RFID_UNREAD;
    int result=rfid_scan_v1(h,&dump->card);
    if (result) return result;
    switch (dump->card.sak) {
    case 9: dump->count=20; break;
    case 8: dump->count=64; break;
    case 0x18: dump->count=256; break;
    default: return RFID_WRONG_CARD;
    }
    bool partial=false;
    for (unsigned first=0;first<dump->count;) {
        unsigned end=first+(first<128 ? 4 : 16);
        if (first) {
            rfid_card_v1 card{};
            result=rfid_scan_v1(h,&card);
            if (result) return result;
            if (card.length!=dump->card.length || card.sak!=dump->card.sak ||
                std::memcmp(card.uid,dump->card.uid,card.length)) return RFID_WRONG_CARD;
        }
        result=rfid_classic_auth(h,first,type,key);
        for (unsigned i=first;i<end;i++) {
            if (!result) result=rfid_classic_read(h,i,dump->data[i]);
            dump->status[i]=static_cast<uint16_t>(result);
            if (result) {
                if (result!=RFID_AUTH_FAILED && result!=RFID_DENIED) return result;
                partial=true;
                if (result==RFID_DENIED) break;
            }
        }
        first=end;
    }
    if (partial) return RFID_PARTIAL;
    return RFID_OK;
}

int32_t rfid_type2_info(rfid_handle h, uint8_t legacy, rfid_type2_info_v1 *info) {
    if (!h || !info || legacy>1) return RFID_INVALID;
    int status=h->request(T2_INFO,9,&legacy,1);
    if (status) return status;
    auto last=h->payload[8];
    if (last!=15 && last!=35 && last!=39 && last!=129 && last!=225) return RFID_PROTOCOL;
    std::memcpy(info->version,h->payload,8);
    info->last_page=h->last_page=last;
    h->legacy=legacy!=0;
    return RFID_OK;
}

int32_t rfid_type2_read(rfid_handle h, uint8_t first, uint8_t count, uint8_t fast,
                        uint8_t *data, uint32_t capacity) {
    if (!h || !data || !count || fast>1 || capacity<4u*count) return RFID_INVALID;
    if (!h->last_page || first+count-1>h->last_page || (fast && h->legacy)) return RFID_DENIED;
    // Do not publish a partial buffer on an RF error.
    uint8_t result[226*4];
    unsigned used=0;
    while (used<count) {
        unsigned page=first+used;
        unsigned limit=fast ? 15 : 4;
        unsigned take=count-used<limit ? count-used : limit;
        // READ always returns four pages. Shift the final window away from lock/config pages.
        unsigned start=(!fast && page+3>h->last_page) ? h->last_page-3u : page;
        uint8_t args[]={uint8_t(start),uint8_t(page+take-1)};
        int status=h->request(fast ? T2_FAST : T2_READ,fast ? take*4 : 16,args,fast ? 2 : 1);
        if (status) return status;
        std::memcpy(result+used*4,h->payload+(page-start)*4,take*4);
        used+=take;
    }
    std::memcpy(data,result,count*4);
    return RFID_OK;
}

int32_t rfid_type2_write(rfid_handle h, uint8_t page, const uint8_t data[4]) {
    if (!h || !data) return RFID_INVALID;
    if (page<4 || page>h->last_page) return RFID_DENIED;
    uint8_t args[5]={page};
    std::memcpy(args+1,data,4);
    return h->request(T2_WRITE,0,args,5);
}

int32_t rfid_type2_auth(rfid_handle h, const uint8_t password[4], uint8_t pack[2]) {
    if (!h || !password || !pack) return RFID_INVALID;
    if (!h->last_page || h->legacy) return RFID_DENIED;
    int status=h->request(T2_AUTH,2,password,4);
    if (!status) std::memcpy(pack,h->payload,2);
    return status;
}

int32_t rfid_type2_counter(rfid_handle h, uint8_t index, uint32_t *value) {
    if (!h || !value || index>2) return RFID_INVALID;
    if (!h->last_page || h->legacy || (h->last_page>=39 && index!=2)) return RFID_DENIED;
    int status=h->request(T2_COUNTER,3,&index,1);
    if (!status) *value=get16(h->payload) | (uint32_t(h->payload[2])<<16);
    return status;
}

int32_t rfid_type2_signature(rfid_handle h, uint8_t signature[32]) {
    if (!h || !signature) return RFID_INVALID;
    if (!h->last_page || h->legacy) return RFID_DENIED;
    int status=h->request(T2_SIGNATURE,32);
    if (!status) std::memcpy(signature,h->payload,32);
    return status;
}

int32_t rfid_ndef_format_v1(rfid_handle h, uint8_t allow_init_cc) {
    if (!h || allow_init_cc>1) return RFID_INVALID;
    const unsigned last=h->last_page;
    const uint8_t cc[]={0xe1,0x10,type2_cc_size(last),0};
    if (!cc[2]) return RFID_WRONG_CARD;
    uint8_t image[226*4], actual[226*4];
    const unsigned size=4*(last+1);
    auto read=[&](uint8_t *p) { return rfid_type2_read(h,0,last+1,0,p,size); };
    int rc=read(image);
    if (rc) return rc;
    const uint8_t zero[8]={};
    const bool init=!std::memcmp(image+12,zero,4);
    if (image[10] || image[11] || (!init && std::memcmp(image+12,cc,4))) return RFID_DENIED;
    const uint8_t empty[8]={3,0,0xfe};
    const uint8_t empty213[8]={1,3,0xa0,0x0c,0x34,3,0,0xfe};
    const uint8_t *target=last==39 ? empty213 : empty;
    bool formatted=!std::memcmp(image+16,target,8) || !std::memcmp(image+16,empty,8);
    if (!init && formatted) return RFID_OK;
    for (unsigned i=24;i<size;i++) if (image[i]) return RFID_NDEF_NOT_EMPTY;
    if (std::memcmp(image+16,zero,8) && std::memcmp(image+16,target,8))
        return RFID_NDEF_NOT_EMPTY;
    if (init) {
        if (!allow_init_cc) return RFID_NDEF_CC_REQUIRED;
        rfid_info_v1 info{};
        if ((rc=rfid_get_info_v1(h,&info))) return rc;
        if (!info.major && info.minor<6) return RFID_NDEF_UNSUPPORTED;
    }
    // Prepare the TLV first. Program the one-time CC only after readback.
    for (int page=5;page>=4;--page) {
        const auto src=target+(page-4)*4;
        if (!std::memcmp(image+page*4,src,4)) continue;
        if ((rc=rfid_type2_write(h,page,src))) return rc;
        std::memcpy(image+page*4,src,4);
    }
    if ((rc=read(actual))) return rc;
    if (std::memcmp(image,actual,size)) return RFID_NDEF_VERIFY;
    if (init) {
        if ((rc=h->request(T2_INIT_CC,0,cc+2,1))) return rc;
        std::memcpy(image+12,cc,4);
        if ((rc=read(actual))) return rc;
        if (std::memcmp(image,actual,size)) return RFID_NDEF_VERIFY;
    }
    return RFID_OK;
}
