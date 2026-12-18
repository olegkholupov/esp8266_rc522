#include "rfid.h"
#include <memory>
#include <algorithm>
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
    uint32_t lease{};
    uint8_t last_page{};
    bool legacy{},watching{},connectedPending{};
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
        const bool longRequest=watching || cmd==CARD_LIST || cmd==CARD_SELECT;
        if ((cmd>=READER_RESET && cmd<CFG_GET) || cmd==LAB_BEGIN || cmd==CFG_REBOOT)
            watching=connectedPending=false;
        if (cmd==CARD_LIST || cmd==CARD_SELECT || cmd==ISO_SESSION || cmd==CARD_SCAN || cmd==CARD_IDENTIFY || cmd==READER_RESET || cmd==T2_INFO) last_page=0;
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
            if (elapsed >= (longRequest ? 3000 : 1000)) break;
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
void rfid_close(rfid_handle h) {
    if (h && h->watching) rfid_watch_end(h);
    if (h && h->lease) rfid_diag_end(h);
    delete h;
}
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
static int diagnostic(rfid_handle h,uint16_t cmd,const uint8_t *input=nullptr,unsigned count=0,
                      void *output=nullptr,unsigned length=0) {
    if (!h || count>64 || (count && !input) || (length && !output)) return RFID_INVALID;
    if (!h->lease) return RFID_LAB_SESSION;
    uint8_t args[68];
    for (unsigned i=0;i<4;i++) args[i]=uint8_t(h->lease>>(8*i));
    if (count) std::memcpy(args+4,input,count);
    int rc=h->request(cmd,length,args,count+4);
    if (rc==RFID_LAB_SESSION) h->lease=0;
    if (!rc && length) std::memcpy(output,h->payload,length);
    return rc;
}
int32_t rfid_diag_begin(rfid_handle h) {
    if (!h) return RFID_INVALID;
    if (h->lease) return RFID_LAB_BUSY;
    h->last_page=0;
    // Correlate requests across reconnects. This is not an authentication secret.
    h->lease=uint32_t(steady_clock::now().time_since_epoch().count())|1u;
    int rc=diagnostic(h,LAB_BEGIN);
    if (rc) h->lease=0;
    return rc;
}
int32_t rfid_diag_end(rfid_handle h) {
    int rc=diagnostic(h,LAB_END);
    if (h) h->lease=0;
    return rc;
}
int32_t rfid_diag_control(rfid_handle h,uint8_t op,uint16_t a,uint16_t b,rfid_control_v1 *out) {
    static_assert(sizeof(*out)==13);
    uint8_t input[]={op,uint8_t(a),uint8_t(a>>8),uint8_t(b),uint8_t(b>>8)};
    return diagnostic(h,LAB_CONTROL,input,sizeof input,out,sizeof *out);
}
int32_t rfid_diag_trace_start(rfid_handle h) {
    uint8_t start=255;
    return diagnostic(h,LAB_TRACE,&start,1);
}
int32_t rfid_diag_trace_stop(rfid_handle h,rfid_trace_v1 *out) {
    if (!out) return RFID_INVALID;
    rfid_trace_v1 result{};
    for (uint8_t page=0;page==0 || page*10<result.count;page++) {
        uint8_t data[64];
        int rc=diagnostic(h,LAB_TRACE,&page,1,data,sizeof data);
        if (rc) return rc;
        if (data[0]>RFID_TRACE_MAX || (page && data[0]!=result.count)) return RFID_PROTOCOL;
        result.count=data[0];
        result.dropped=read32(data)>>8;
        for (unsigned i=0;i<10 && page*10+i<result.count;i++) {
            auto p=data+4+6*i;
            result.entries[page*10+i]={read32(p),p[4],p[5],{}};
        }
    }
    *out=result;
    return 0;
}
int32_t rfid_diag_keep(rfid_handle h) {return diagnostic(h,LAB_KEEP);}
int32_t rfid_diag_snapshot(rfid_handle h,uint8_t out[64]) {return diagnostic(h,LAB_SNAPSHOT,nullptr,0,out,64);}
int32_t rfid_diag_read(rfid_handle h,uint8_t reg,uint8_t *out) {return diagnostic(h,LAB_READ,&reg,1,out,1);}
int32_t rfid_diag_modify(rfid_handle h,uint8_t reg,uint8_t mask,uint8_t bits,uint8_t *out) {
    uint8_t p[]={reg,mask,bits};
    return diagnostic(h,LAB_MODIFY,p,3,out,1);
}
int32_t rfid_diag_fifo_write(rfid_handle h,const uint8_t *p,uint32_t count) {
    return count && count<=64 ? diagnostic(h,LAB_FIFO_WRITE,p,count) : RFID_INVALID;
}
int32_t rfid_diag_fifo_read(rfid_handle h,uint8_t *p,uint32_t count) {
    uint8_t n=uint8_t(count);
    return count && count<=64 ? diagnostic(h,LAB_FIFO_READ,&n,1,p,n) : RFID_INVALID;
}
int32_t rfid_diag_flush(rfid_handle h) {return diagnostic(h,LAB_FLUSH);}
int32_t rfid_diag_crc(rfid_handle h,const uint8_t *p,uint32_t count,uint16_t *out) {
    if (!out || !count || count>64) return RFID_INVALID;
    uint8_t data[2];
    int rc=diagnostic(h,LAB_CRC,p,count,data,2);
    if (rc) return rc;
    *out=get16(data);
    uint16_t crc=0x6363;
    for (unsigned i=0;i<count;i++) {
        crc^=p[i];
        for (int j=0;j<8;j++) crc=(crc>>1)^((crc&1)?0x8408:0);
    }
    return crc==*out ? RFID_OK : RFID_LAB_VERIFY;
}
int32_t rfid_diag_selftest(rfid_handle h,rfid_selftest_v1 *out) {
    // NXP MFRC522 Rev. 3.9 section 16.1.1. No alias for unrecognized clones.
    static const uint8_t refs[2][64]={
        {0x00,0xc6,0x37,0xd5,0x32,0xb7,0x57,0x5c,0xc2,0xd8,0x7c,0x4d,0xd9,0x70,0xc7,0x73,
         0x10,0xe6,0xd2,0xaa,0x5e,0xa1,0x3e,0x5a,0x14,0xaf,0x30,0x61,0xc9,0x70,0xdb,0x2e,
         0x64,0x22,0x72,0xb5,0xbd,0x65,0xf4,0xec,0x22,0xbc,0xd3,0x72,0x35,0xcd,0xaa,0x41,
         0x1f,0xa7,0xf3,0x53,0x14,0xde,0x7e,0x02,0xd9,0x0f,0xb5,0x5e,0x25,0x1d,0x29,0x79},
        {0x00,0xeb,0x66,0xba,0x57,0xbf,0x23,0x95,0xd0,0xe3,0x0d,0x3d,0x27,0x89,0x5c,0xde,
         0x9d,0x3b,0xa7,0x00,0x21,0x5b,0x89,0x82,0x51,0x3a,0xeb,0x02,0x0c,0xa5,0x00,0x49,
         0x7c,0x84,0x4d,0xb3,0xcc,0xd2,0x1b,0x81,0x5d,0x48,0x76,0xd5,0x71,0x61,0x21,0xa9,
         0x86,0x96,0x83,0x38,0xcf,0x9d,0x5b,0x6d,0xdc,0x15,0xba,0x3e,0x7d,0x95,0x3b,0x2f}};
    if (!out) return RFID_INVALID;
    *out={};
    int rc=rfid_diag_read(h,0x37,&out->version);
    if (rc) return rc;
    uint8_t repeat[64];
    rc=diagnostic(h,LAB_SELF,nullptr,0,out->signature,64);
    if (!rc) rc=diagnostic(h,LAB_SELF,nullptr,0,repeat,64);
    if (rc) return rc;
    if (std::memcmp(repeat,out->signature,64)) out->verdict=RFID_TEST_UNSTABLE;
    else if (out->version==0x91 || out->version==0x92)
        out->verdict=std::memcmp(refs[out->version-0x91],repeat,64) ? RFID_TEST_FAIL : RFID_TEST_PASS;
    return 0;
}
int32_t rfid_diag_spi(rfid_handle h,uint8_t mhz,uint32_t samples,rfid_spi_v1 *out) {
    if (!out || !samples || samples>10000) return RFID_INVALID;
    *out={};
    out->min_us=UINT32_MAX;
    while (out->samples<samples) {
        uint32_t n=samples-out->samples;
        uint8_t args[]={uint8_t(n>64 ? 64 : n),mhz},data[16];
        int rc=diagnostic(h,LAB_SPI,args,2,data,16);
        if (rc) return rc;
        out->samples+=args[0];
        out->errors+=read32(data);
        if (read32(data+4)<out->min_us) out->min_us=read32(data+4);
        if (read32(data+8)>out->max_us) out->max_us=read32(data+8);
        out->total_us+=read32(data+12);
    }
    return 0;
}

int32_t rfid_sim_tag(rfid_handle h,uint8_t kind) {
    if (!h || !h->response.simulated || h->lease || kind>2) return RFID_INVALID;
    auto &s=h->sim;
    s.population=0;
    if (kind==2 && !s.pages[0]) {
        auto fixture=std::make_unique<simulator>();
        reply out{};
        if (!simulate_open(fixture.get(),&out,"sim://ntag216")) return RFID_INVALID;
        std::memcpy(s.pages,fixture->pages,sizeof s.pages);
    }
    s.last=kind==2 ? 225 : 0;
    s.storage=kind==2 ? 19 : 0;
    s.uid_size=kind==2 ? 7 : 4;
    s.fault=kind ? 0 : 1;
    s.reader.selected=s.reader.authenticated=s.reader.transfer_ready=0;
    h->last_page=0;
    return 0;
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
int32_t rfid_led_get(rfid_handle h,uint8_t *mask,uint8_t *on) {
    if (!h || !mask || !on) return RFID_INVALID;
    int rc=h->request(LED_GET,2);
    if (!rc) { *mask=h->payload[0]; *on=h->payload[1]; }
    return rc;
}
int32_t rfid_poll_get_v1(rfid_handle h,rfid_poll_v1 *poll) {
    if (!h || !poll) return RFID_INVALID;
    auto rc=h->request(POLL_GET,3);
    if (!rc) std::memcpy(poll,h->payload,3);
    return rc;
}
int32_t rfid_poll_apply_v1(rfid_handle h,const rfid_poll_v1 *poll) {
    return h && poll ? h->request(POLL_APPLY,0,reinterpret_cast<const uint8_t*>(poll),3) : RFID_INVALID;
}
int32_t rfid_config_apply_all_v1(rfid_handle h,const rfid_config_v1 *v,uint8_t mask,const rfid_poll_v1 *poll) {
    if (!h || !v || !poll) return RFID_INVALID;
    uint8_t bytes[sizeof *v+4];
    std::memcpy(bytes,v,sizeof *v);
    bytes[sizeof *v]=mask;
    std::memcpy(bytes+sizeof *v+1,poll,3);
    return h->request(CFG_APPLY_ALL,0,bytes,sizeof bytes);
}
static int32_t beginWatch(rfid_handle h,uint16_t command) {
    if (!h) return RFID_INVALID;
    int rc=h->request(command);
    if (!rc) {
        h->watching=h->connectedPending=true;
        h->last_page=0;
    }
    return rc;
}
int32_t rfid_watch_begin(rfid_handle h) { return beginWatch(h,WATCH_BEGIN); }
int32_t rfid_watch_multi(rfid_handle h) { return beginWatch(h,WATCH_MULTI); }
int32_t rfid_watch_end(rfid_handle h) {
    if (!h) return RFID_INVALID;
    int rc=h->request(WATCH_END);
    h->watching=h->connectedPending=false;
    return rc;
}
int32_t rfid_wait_event_v1(rfid_handle h,uint32_t wait_ms,rfid_event_v1 *event) {
    if (!h || !event) return RFID_INVALID;
    if (!h->watching) return RFID_WATCH_INACTIVE;
    *event={};
    if (h->connectedPending) {
        h->connectedPending=false;
        event->kind=RFID_READER_CONNECTED;
        return RFID_OK;
    }
    const auto until=steady_clock::now()+milliseconds(wait_ms);
    for (;;) {
        int rc=h->request(WATCH_NEXT,32);
        if (rc==RFID_TIMEOUT || rc==RFID_IO) {
            h->watching=false;
            event->kind=RFID_READER_DISCONNECTED;
            event->error=rc;
            return RFID_OK;
        }
        if (rc==RFID_WATCH_INACTIVE) h->watching=false;
        if (rc) return rc;
        auto p=h->payload;
        if (*p) {
            auto valid=[](unsigned n){return !n || n==4 || n==7 || n==10;};
            if ((*p>3 && *p!=6) || !valid(p[10]) || !valid(p[21]) || p[1]>1) return RFID_PROTOCOL;
            event->kind=*p; event->overflow=p[1]; event->sequence=get16(p+2);
            event->uptime_ms=read32(p+4); event->error=get16(p+8);
            event->previous_length=p[10]; event->length=p[21];
            std::memcpy(event->previous,p+11,10);
            std::memcpy(event->uid,p+22,10);
            return RFID_OK;
        }
        if (steady_clock::now()>=until) return RFID_OK;
        std::this_thread::sleep_until(std::min(until,steady_clock::now()+milliseconds(40)));
        if (steady_clock::now()>=until) return RFID_OK;
    }
}
int32_t rfid_config_apply_led_v1(rfid_handle h,const rfid_config_v1 *v,uint8_t mask) {
    if (!h || !v) return RFID_INVALID;
    uint8_t bytes[sizeof *v+1];
    std::memcpy(bytes,v,sizeof *v);
    bytes[sizeof *v]=mask;
    return h->request(CFG_APPLY_LED,0,bytes,sizeof bytes);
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

int32_t rfid_iso_session_v1(rfid_handle h,rfid_iso_v1 *out) {
    if (!h || !out) return RFID_INVALID;
    static_assert(sizeof(*out)==116);
    int status=h->request(ISO_SESSION,116);
    if (status) return status;
    rfid_iso_v1 value{};
    std::memcpy(&value,h->payload,sizeof value);
    value.error=get16(h->payload);
    if (value.version!=1 || value.failed>16 || bool(value.failed)!=bool(value.error)) return RFID_PROTOCOL;
    for (auto &slot:value.phases) if (slot.observed>1) return RFID_PROTOCOL;
    *out=value;
    return RFID_OK;
}

int32_t rfid_inventory_trace_get_v1(rfid_handle h,rfid_inventory_trace_v1 *result) {
    static_assert(sizeof(*result)==116);
    if (!h || !result) return RFID_INVALID;
    int rc=h->request(INVENTORY_TRACE,116);
    if (rc) return rc;
    if (h->payload[0]>14) return RFID_PROTOCOL;
    std::memcpy(result,h->payload,sizeof *result);
    return RFID_OK;
}
static int32_t inventory(rfid_handle h,const uint8_t *uid,unsigned length,rfid_inventory_v1 *result) {
    static_assert(sizeof(*result)==100);
    int rc=h->request(uid ? CARD_SELECT : CARD_LIST,100,uid,length);
    if (rc) return rc;
    rfid_inventory_v1 v{};
    std::memcpy(&v,h->payload,sizeof v);
    if (v.count>8 || v.truncated>1 || (v.truncated && v.count!=8)) return RFID_PROTOCOL;
    for (int i=0;i<v.count;i++) {
        const auto &c=v.cards[i];
        if ((c.length!=4 && c.length!=7 && c.length!=10) || (c.sak&4)) return RFID_PROTOCOL;
        for (int j=0;j<i;j++)
            if (v.cards[j].length==c.length && !std::memcmp(v.cards[j].uid,c.uid,c.length)) return RFID_PROTOCOL;
    }
    *result=v;
    return RFID_OK;
}
int32_t rfid_inventory_get_v1(rfid_handle h,rfid_inventory_v1 *result) {
    if (!h || !result) return RFID_INVALID;
    return inventory(h,nullptr,0,result);
}
int32_t rfid_select_uid_v1(rfid_handle h,const uint8_t *uid,uint8_t length,rfid_picc_v1 *result) {
    if (!h || !uid || !result || (length!=4 && length!=7 && length!=10)) return RFID_INVALID;
    rfid_inventory_v1 v{};
    int rc=inventory(h,uid,length,&v);
    if (rc) return rc;
    if (v.count!=1 || v.cards[0].length!=length || std::memcmp(uid,v.cards[0].uid,length)) return RFID_PROTOCOL;
    *result=v.cards[0];
    return RFID_OK;
}

int32_t rfid_identify_v1(rfid_handle h,rfid_tag_identity_v1 *result) {
    if (!h || !result) return RFID_INVALID;
    static_assert(sizeof(*result)==34);
    int status=h->request(CARD_IDENTIFY,24);
    if (status) return status;
    rfid_tag_identity_v1 v{};
    std::memcpy(&v,h->payload,24);
    auto &c=v.card;
    if ((c.length!=4 && c.length!=7 && c.length!=10) || (c.sak&4)) return RFID_PROTOCOL;
    bool candidate=!c.sak && c.length==7;
    if (v.probe>RFID_NAK || candidate!=(v.probe!=0) ||
        (v.probe!=RFID_VERSION_OK && v.last_page)) return RFID_PROTOCOL;
    if (candidate) {
        v.model=RFID_TYPE2_CANDIDATE;
        if (v.probe==RFID_VERSION_OK) {
            v.vendor_id=v.version[1];
            v.capabilities=RFID_CAP_VERSION;
        }
        switch (v.last_page) {
        case 0: break;
        case 15: v.model=RFID_UL11; break;
        case 35: v.model=RFID_UL21; break;
        case 39: v.model=RFID_NTAG213; break;
        case 129: v.model=RFID_NTAG215; break;
        case 225: v.model=RFID_NTAG216; break;
        default: return RFID_PROTOCOL;
        }
        if (v.last_page) {
            v.unit_bytes=4;
            v.units=v.last_page-3;
            v.user_bytes=4*v.units;
            v.capabilities|=RFID_CAP_READ|RFID_CAP_WRITE|RFID_CAP_FAST_READ|RFID_CAP_PASSWORD|
                            RFID_CAP_COUNTER|RFID_CAP_SIGNATURE|RFID_CAP_NDEF;
            h->last_page=v.last_page;
            h->legacy=false;
        }
    } else if (c.length!=10 && (c.sak==9 || c.sak==8 || c.sak==0x18)) {
        v.model=c.sak==9 ? RFID_CLASSIC_MINI : c.sak==8 ? RFID_CLASSIC_1K : RFID_CLASSIC_4K;
        v.unit_bytes=16;
        v.units=c.sak==9 ? 20 : c.sak==8 ? 64 : 256;
        // Exclude the manufacturer block and one trailer per sector.
        v.user_bytes=16*(v.units-1-(c.sak==9 ? 5 : c.sak==8 ? 16 : 40));
        v.capabilities=RFID_CAP_READ|RFID_CAP_WRITE|RFID_CAP_CLASSIC_AUTH|RFID_CAP_VALUE;
    }
    *result=v;
    return RFID_OK;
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

int32_t rfid_classic_decode_v1(uint8_t block,const uint8_t raw[4],rfid_classic_access_v1 *out) {
    static_assert(sizeof(*out)==20);
    if (!raw || !out) return RFID_INVALID;
    rfid_classic_access_v1 v{};
    std::memcpy(v.raw,raw,4);
    *out={};
    if (!classic_conditions(v.raw,v.codes)) return RFID_BAD_ACCESS;
    v.sector=block<128 ? block/4 : 32+(block-128)/16;
    v.trailer=block|(block<128 ? 3 : 15);
    v.group=block<128 ? block%4 : (block%16)/5;
    // NXP MF1S50YYX_V1 tables 7 and 8, indexed as C1:C2:C3.
    unsigned t=v.codes[3];
    v.write_key_a=v.write_key_b=classic_key_writer(t);
    v.read_key_b=t<=2 ? 1 : 0;
    v.read_access=t<=2 ? 1 : 3;
    v.write_access=t==1 ? 1 : (t==3 || t==5) ? 2 : 0;
    if (v.group!=3) {
        static constexpr uint8_t rights[8][4]={
            {3,3,3,3},{3,0,0,3},{3,0,0,0},{2,2,0,0},
            {3,2,0,0},{2,0,0,0},{3,2,2,3},{0,0,0,0}
        };
        // A readable Key B is data, never an effective credential.
        auto row=rights[v.codes[v.group]];
        v.read=row[0]&v.read_access;
        if (block) {
            v.write=row[1]&v.read_access;
            v.increment=row[2]&v.read_access;
            v.decrement=row[3]&v.read_access;
        }
    }
    *out=v;
    return RFID_OK;
}

int32_t rfid_classic_access_get_v1(rfid_handle h,uint8_t block,rfid_classic_access_v1 *out) {
    if (!h || !out) return RFID_INVALID;
    *out={};
    int rc=h->request(CLASSIC_ACCESS,4,&block,1);
    return rc ? rc : rfid_classic_decode_v1(block,h->payload,out);
}

int32_t rfid_classic_rekey_v1(rfid_handle h,uint8_t block,const uint8_t expected[4],
                              const uint8_t a[6],const uint8_t b[6]) {
    if (!h || !expected || !a || !b) return RFID_INVALID;
    rfid_classic_access_v1 v{};
    int rc=rfid_classic_decode_v1(block,expected,&v);
    if (rc) return rc;
    if (!v.write_key_a || !v.write_key_b) return RFID_DENIED;
    uint8_t args[17]={block};
    std::memcpy(args+1,a,6);
    std::memcpy(args+7,expected,4);
    std::memcpy(args+11,b,6);
    rc=h->request(CLASSIC_REKEY,0,args,sizeof args);
    for (volatile uint8_t &x : args) x=0;
    return rc;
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

int32_t rfid_type2_security_get_v1(rfid_handle h,rfid_type2_security_v1 *result) {
    static_assert(sizeof(*result)==43);
    if (!h || !result) return RFID_INVALID;
    *result={};
    if (!h->last_page) return RFID_DENIED;
    rfid_type2_security_v1 v{};
    v.last_page=h->last_page;
    v.legacy=h->legacy;
    v.auth0=255;
    uint8_t page[4];
    int rc=rfid_type2_read(h,2,1,!v.legacy,page,sizeof page);
    if (rc) return rc;
    std::memcpy(v.static_lock,page+2,2);
    if (!v.legacy) {
        unsigned offset=v.last_page==15 ? 0 : 4;
        rc=h->request(T2_SECURITY,8+offset);
        if (rc) return rc;
        if (offset) std::memcpy(v.dynamic_lock,h->payload,3);
        v.auth0=h->payload[offset+3];
        v.access=h->payload[offset+4];
        v.auth_limit=v.access&7;
        v.read_protected=v.access>>7;
        v.config_locked=(v.access>>6)&1;
        if (v.last_page>=39) {
            v.counter_enabled=(v.access>>4)&1;
            v.counter_protected=(v.access>>3)&1;
        }
    }
    for (unsigned i=3;i<=v.last_page;i++) {
        unsigned bit=i<16 ? i : (i-16)/t2_lock_step(v.last_page);
        const auto *locks=i<16 ? v.static_lock : v.dynamic_lock;
        if (locks[bit/8]&(1u<<(bit%8))) v.locked[i/8]|=1u<<(i%8);
    }
    *result=v;
    return RFID_OK;
}

static int32_t t2_change(rfid_handle h,uint16_t cmd,const uint8_t *data,unsigned size) {
    if (!h || !data) return RFID_INVALID;
    if (h->legacy || !h->last_page) return RFID_DENIED;
    return h->request(cmd,0,data,size);
}
int32_t rfid_type2_password_v1(rfid_handle h,const uint8_t *password) {
    return t2_change(h,T2_PASSWORD,password,4);
}
int32_t rfid_type2_pack_v1(rfid_handle h,const uint8_t *pack) {
    return t2_change(h,T2_PACK,pack,2);
}
int32_t rfid_type2_policy_v1(rfid_handle h,uint8_t field,uint8_t expected,uint8_t value) {
    if (field>1) return RFID_INVALID;
    uint8_t args[]={field,expected,value};
    int rc=t2_change(h,T2_POLICY,args,3);
    if (rc) return rc;
    rfid_type2_security_v1 v{};
    rc=rfid_type2_security_get_v1(h,&v);
    if (rc) return rc;
    return (field ? v.access : v.auth0)==value ? RFID_OK : RFID_PROTOCOL;
}
int32_t rfid_type2_lock_permanent_v1(rfid_handle h,uint8_t first,uint8_t last) {
    if (!h || first<4 || first>last) return RFID_INVALID;
    if (!h->last_page || h->legacy || last>h->last_page) return RFID_DENIED;
    unsigned step=t2_lock_step(h->last_page);
    if (first<16 ? first!=last : ((first-16)%step || last!=std::min<unsigned>(first+step-1,h->last_page)))
        return RFID_INVALID;
    uint8_t args[]={first,last};
    int rc=t2_change(h,T2_LOCK,args,2);
    if (rc) return rc;
    rfid_type2_security_v1 v{};
    rc=rfid_type2_security_get_v1(h,&v);
    if (rc) return rc;
    if (!(v.locked[first/8]&(1u<<(first%8)))) return RFID_DENIED;
    return RFID_OK;
}
int32_t rfid_type2_increment_v1(rfid_handle h,uint8_t index,uint32_t amount) {
    if (!h || index>2 || !amount || amount>0xffffff) return RFID_INVALID;
    if (h->last_page>35) return RFID_DENIED;
    uint8_t args[]={index,uint8_t(amount),uint8_t(amount>>8),uint8_t(amount>>16)};
    return t2_change(h,T2_INCREMENT,args,4);
}
int32_t rfid_type2_tearing_v1(rfid_handle h,uint8_t index,uint8_t *status) {
    if (!h || !status || index>2) return RFID_INVALID;
    if (!h->last_page || h->legacy || h->last_page>35) return RFID_DENIED;
    int rc=h->request(T2_TEARING,1,&index,1);
    if (!rc) *status=h->payload[0];
    return rc;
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
