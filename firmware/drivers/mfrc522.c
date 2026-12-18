#include "drivers/mfrc522.h"
#include "wire.h"
#include "src/lab.h"
#include <string.h>
#ifdef __XTENSA__
#define RF_CODE __attribute__((section(".irom0.text")))
#else
#define RF_CODE
#endif

enum { IDLE, RESET_LOW, RESET_WAIT, FIELD_WAIT, ATQA, SERIAL, SELECTED, AUTH, READING, WRITE_ADDRESS, WRITE_DATA,
       VALUE_ADDRESS, VALUE_OPERAND, TRANSFER_ACK, TYPE2, HALT_WAIT, HALTED_REQ, LIST_HALT };
enum { CMD=1, IRQ_ENABLE=2, IRQ=4, ERR=6, FIFO=9, LEVEL=10, CONTROL=12,
       FRAMING=13, TX_CONTROL=0x14, TX_ASK=0x15, VERSION=0x37 };
enum { MISSING=0x101, BUS_ERROR=0x102, ABSENT=0x201, COLLISION=0x203,
       TIMEOUT=0x204, BAD_FRAME=0x205 };

static uint8_t transfer(mfrc522 *r, uint8_t address, uint8_t value) {
    uint8_t result=0;
    if (!r->fault && !r->bus.exchange(r->bus.context,address,value,&result))
        r->fault=1;
#if RFID_ENABLE_ENGINEERING
    if (r->tracing && r->lease) {
        if (r->trace_count<60) {
            uint8_t *e=r->trace[r->trace_count++];
            uint32_t t=r->bus.micros ? r->bus.micros()-r->trace_start : 0;
            for (int i=0;i<4;i++) e[i]=t>>(8*i);
            unsigned reg=(address>>1)&63;
            e[4]=reg|(address&128)|(r->fault ? 64 : 0);
            e[5]=(reg==9 || reg==0x21 || reg==0x22) ? 0 : (address&128 ? result : value);
        } else if (r->trace_dropped<0xffffff) r->trace_dropped++;
    }
#endif
    return result;
}

uint8_t read_reg(mfrc522 *r, unsigned reg) {
    return transfer(r,0x80 | (reg<<1),0);
}

void write_reg(mfrc522 *r, unsigned reg, uint8_t value) {
    transfer(r,reg<<1,value);
}

static uint16_t crc_a(const uint8_t *p, unsigned n) {
    uint16_t crc=0x6363;
    while (n--) {
        crc ^= *p++;
        for (int i=0;i<8;i++)
            crc=(crc>>1) ^ ((crc&1) ? 0x8408 : 0);
    }
    return crc;
}

static void send_frame(mfrc522 *r, uint8_t phase, const uint8_t *data,
                       unsigned n, uint8_t bits, uint32_t now) {
    write_reg(r,CMD,0);
    write_reg(r,IRQ,0x7f);
    write_reg(r,LEVEL,0x80);
    for (unsigned i=0;i<n;i++) write_reg(r,FIFO,data[i]);
    write_reg(r,FRAMING,bits);
    write_reg(r,CMD,0x0c);
    write_reg(r,FRAMING,0x80|bits);
    r->phase=phase;
    r->started=now;
}

static RF_CODE void restart_search(mfrc522 *r, uint16_t seq, uint16_t cmd, uint32_t now) {
    r->seq=seq;
    r->command=cmd;
    r->started=now;
    r->transfer_ready=0;
    r->t2_verified=0;
    r->t2_last=0;
    if (cmd==ISO_SESSION || cmd==CARD_LIST || cmd==CARD_SELECT) {
        for (unsigned i=0;i<sizeof r->iso;i++) r->iso[i]=0;
        r->iso_step=0;
    }
    r->phase=RESET_LOW;
    r->fault=0;
    r->selected=r->authenticated=0;
    r->level=0;
    for (unsigned i=0;i<sizeof r->card;i++) r->card[i]=0;
    if (r->bus.reset) r->bus.reset(r->bus.context,1);
}

void reader_start(mfrc522 *r, uint16_t seq, uint16_t cmd, uint32_t now) {
    if (cmd==CARD_LIST || cmd==CARD_SELECT) memset(r->inv_trace,0,sizeof r->inv_trace);
    restart_search(r,seq,cmd,now);
}

enum { AUTH_FAILED=0x301, DENIED=0x302, NEED_AUTH=0x304, WRONG_CARD=0x305 };

// Keep the card and optional GET_VERSION in one RF session.
static RF_CODE void identity_reply(mfrc522 *r,reply *out,uint8_t probe,const uint8_t *version) {
    uint8_t data[24]={0};
    memcpy(data,r->card,14);
    data[14]=probe;
    data[15]=r->t2_last;
    if (version) memcpy(data+16,version,8);
    out->size=encode(out->bytes,RESPONSE,r->seq,r->command,data,sizeof data);
    r->phase=IDLE;
}

static void finish(mfrc522 *r, reply *out, unsigned error) {
    if (r->command==CLASSIC_REKEY) {
        memset(r->write_frame,0,sizeof r->write_frame);
        r->authenticated=r->selected=0;
        write_reg(r,8,0);
    }
    if (r->phase>=ATQA) write_reg(r,CMD,0);
    if (r->fault) error=BUS_ERROR;
    // Retry once after a collision, respecting any explicitly configured gain.
    if ((r->command==CARD_LIST || r->command==CARD_SELECT) && r->gain==255 &&
        (error==TIMEOUT || error==BAD_FRAME) && (r->iso[2] || r->iso[3]) &&
        !(r->inv_trace[1]&1)) {
        r->inv_trace[1]|=1;
        restart_search(r,r->seq,r->command,out->now);
        return;
    }
    if (error) {
        r->transfer_ready=0;
        r->selected=r->authenticated=0;
        write_reg(r,8,0);
    }
#if RFID_ENABLE_ENGINEERING
    if (!error && (r->command==READER_RESET || r->command==READER_VERSION))
        r->lab_failed=0;
    if (r->command>=LAB_BEGIN) {
        lab_finish(r,out,error);
        return;
    }
#endif
    if (!error && (r->command==CARD_LIST || r->command==CARD_SELECT)) {
        out->size=encode(out->bytes,RESPONSE,r->seq,r->command,r->iso,100);
        r->phase=IDLE;
        return;
    }
    if (r->command==ISO_SESSION) {
        // Preserve the successful prefix even when a later RF exchange fails.
        r->iso[0]=(uint8_t)error;
        r->iso[1]=error>>8;
        r->iso[2]=error ? r->iso_step+1 : 0;
        r->iso[3]=1;
        r->selected=r->authenticated=0;
        out->size=encode(out->bytes,RESPONSE,r->seq,r->command,r->iso,sizeof r->iso);
        r->phase=IDLE;
        return;
    }
    uint8_t code[2]={(uint8_t)error,(uint8_t)(error>>8)};
    if (r->command==CARD_IDENTIFY) {
        if (!error) return identity_reply(r,out,0,0);
        // Silence or NAK is not evidence that the card is original Ultralight.
        if (r->phase==TYPE2 && (error==TIMEOUT || error==DENIED))
            return identity_reply(r,out,error==TIMEOUT ? 2 : 3,0);
    }
    int scan=r->command==CARD_SCAN;
    out->size=encode(out->bytes,error ? ERROR_RESPONSE : RESPONSE,r->seq,r->command,
        error ? code : scan ? r->card : &r->version,error ? 2 : scan ? 14 : r->command>=CLASSIC_AUTH ? 0 : 1);
    r->phase=IDLE;
}


// Last writable user page. Never infer capacity from ATQA/SAK alone.
static unsigned user_end(const uint8_t *v) {
    if (v[0] || v[1]!=4 || v[4]!=1 || v[5] || v[7]!=3) return 0;
    if (v[2]==4 && v[3]==2)
        return v[6]==0x0f ? 39 : v[6]==0x11 ? 129 : v[6]==0x13 ? 225 : 0;
    if (v[2]==3 && (v[3]==1 || v[3]==2))
        return v[6]==0x0b ? 15 : v[6]==0x0e ? 35 : 0;
    return 0;
}

RF_CODE void type2_start(mfrc522 *r, uint16_t seq, uint16_t cmd, const uint8_t *a,
                 uint32_t now, void *out) {
    r->seq=seq;
    r->command=cmd;
    r->started=now;
    if (!r->selected || r->card[2]!=0 || r->card[3]!=7)
        return finish(r,out,WRONG_CARD);
    if (cmd!=T2_INFO && !r->t2_last) return finish(r,out,WRONG_CARD);
    if (r->t2_legacy && cmd>T2_WRITE && cmd!=T2_INIT_CC) return finish(r,out,DENIED);
    uint8_t f[8]={0};
    unsigned n=2;
    switch (cmd) {
    case T2_INFO:
        if (a[0]>1) return finish(r,out,DENIED);
        r->t2_last=0;
        r->t2_legacy=a[0];
        // Original Ultralight has no GET_VERSION. Probe with READ 0.
        f[0]=a[0] ? 0x30 : 0x60;
        n=a[0] ? 2 : 1;
        r->t2_expected=a[0] ? 16 : 8;
        break;
    case T2_INIT_CC:
        // Only accept the profile-specific size. No arbitrary page 3 writes.
        if (!a[0] || a[0]!=type2_cc_size(r->t2_last)) return finish(r,out,DENIED);
        f[0]=0x30; f[1]=2; r->t2_expected=16;
        break;
    case T2_READ:
        if (a[0]+3>r->t2_last) return finish(r,out,DENIED);
        f[0]=0x30; f[1]=a[0]; r->t2_expected=16;
        break;
    case T2_WRITE:
        if (a[0]<4 || a[0]>r->t2_last) return finish(r,out,DENIED);
        f[0]=0xa2;
        for (int i=0;i<5;i++) f[i+1]=a[i];
        n=6; r->t2_expected=0;
        break;
    case T2_FAST:
        if (a[1]<a[0] || a[1]>r->t2_last || a[1]-a[0]>=15)
            return finish(r,out,DENIED);
        f[0]=0x3a; f[1]=a[0]; f[2]=a[1]; n=3;
        r->t2_expected=4*(a[1]-a[0]+1);
        break;
    case T2_AUTH:
        f[0]=0x1b;
        for (int i=0;i<4;i++) f[i+1]=a[i];
        n=5; r->t2_expected=2;
        break;
    case T2_COUNTER:
        if (a[0]>2 || (r->t2_last>=39 && a[0]!=2)) return finish(r,out,DENIED);
        f[0]=0x39; f[1]=a[0]; r->t2_expected=3;
        break;
    case T2_SECURITY:
        // FAST_READ excludes both write-only credential pages.
        f[0]=0x3a; f[1]=r->t2_last+1; f[2]=t2_config_page(r->t2_last)+1;
        n=3; r->t2_expected=4*(f[2]-f[1]+1);
        break;
    case T2_TEARING:
    case T2_INCREMENT:
        if (r->t2_last>35 || a[0]>2) return finish(r,out,DENIED);
        f[1]=a[0];
        if (cmd==T2_TEARING) { f[0]=0x3e; r->t2_expected=1; }
        else {
            if (!(a[1]|a[2]|a[3])) return finish(r,out,DENIED);
            f[0]=0xa5; memcpy(f+2,a+1,3); n=6; r->t2_expected=0;
        }
        break;
    case T2_POLICY:
        // Only AUTH0 and the documented mutable ACCESS bits are editable.
        if (!r->t2_verified || a[0]>1 ||
            (!a[0] && (a[2]<4 || (a[2]>r->t2_last && a[2]!=255))) ||
            (a[0] && ((a[1]^a[2]) & (r->t2_last>=39 ? 0x60 : 0x78))))
            return finish(r,out,DENIED);
        memcpy(r->policy,a,3);
        f[0]=0x3a; f[1]=f[2]=t2_config_page(r->t2_last)+a[0];
        n=3; r->t2_expected=4;
        break;
    case T2_PASSWORD:
    case T2_PACK:
        if (!r->t2_verified) return finish(r,out,DENIED);
        f[0]=0xa2; f[1]=t2_config_page(r->t2_last)+(cmd==T2_PASSWORD ? 2 : 3);
        memcpy(f+2,a,cmd==T2_PASSWORD ? 4 : 2);
        n=6; r->t2_expected=0;
        r->t2_verified=0;
        break;
    case T2_LOCK: {
        // Accept exactly one hardware group, never round outward.
        unsigned first=a[0], step=t2_lock_step(r->t2_last);
        if (!r->t2_verified || first<4 || first>r->t2_last) return finish(r,out,DENIED);
        unsigned end=first<16 ? first : first+step-1;
        if (end>r->t2_last) end=r->t2_last;
        if (a[1]!=end || (first>=16 && (first-16)%step)) return finish(r,out,DENIED);
        unsigned bit=first<16 ? first : (first-16)/step;
        f[0]=0xa2; f[1]=first<16 ? 2 : r->t2_last+1;
        f[(first<16 ? 4 : 2)+bit/8]=1u<<(bit%8);
        n=6; r->t2_expected=0;
        break;
    }
    case T2_SIGNATURE:
        f[0]=0x3c; r->t2_expected=32;
        break;
    default: return finish(r,out,DENIED);
    }
    uint16_t crc=crc_a(f,n);
    f[n]=(uint8_t)crc;
    f[n+1]=crc>>8;
    send_frame(r,TYPE2,f,n+2,0,now);
    if (cmd==T2_AUTH || cmd==T2_PASSWORD || cmd==T2_PACK)
        for (unsigned i=0;i<sizeof f;i++) ((volatile uint8_t*)f)[i]=0;
}

static RF_CODE void type2_result(mfrc522 *r, reply *out, unsigned n) {
    unsigned bits=read_reg(r,CONTROL)&7;
    if (n==1 && bits==4) {
        if ((read_reg(r,FIFO)&15)!=10)
            return finish(r,out,r->command==T2_AUTH ? AUTH_FAILED : DENIED);
        return finish(r,out,(r->command==T2_WRITE || (r->command>=T2_INCREMENT && r->command<=T2_LOCK && !r->t2_expected) || (r->command==T2_INIT_CC && !r->t2_expected)) ? 0 : BAD_FRAME);
    }
    uint8_t buf[64];
    if (bits || !r->t2_expected || n!=r->t2_expected+2u || n>sizeof buf)
        return finish(r,out,BAD_FRAME);
    for (unsigned i=0;i<n;i++) buf[i]=read_reg(r,FIFO);
    if (r->fault || crc_a(buf,n)) return finish(r,out,BAD_FRAME);
    n-=2;
    if (r->command==T2_AUTH) r->t2_verified=1;
    if (r->command==T2_POLICY) {
        unsigned offset=r->policy[0] ? 0 : 3;
        if (buf[offset]!=r->policy[1] || (r->policy[0] && (buf[0]&0x40)))
            return finish(r,out,DENIED);
        uint8_t frame[8]={0xa2,t2_config_page(r->t2_last)+r->policy[0]};
        memcpy(frame+2,buf,4);
        frame[2+offset]=r->policy[2];
        uint16_t crc=crc_a(frame,6);
        frame[6]=crc; frame[7]=crc>>8;
        r->t2_expected=0;
        send_frame(r,TYPE2,frame,8,0,out->now);
        return;
    }
    if (r->command==T2_INIT_CC) {
        // READ 2 returns locks, OTP/CC and the first two user pages.
        static const uint8_t empty[8]={3,0,0xfe};
        static const uint8_t empty213[8]={1,3,0xa0,0x0c,0x34,3,0,0xfe};
        const uint8_t *expected=r->t2_last==39 ? empty213 : empty;
        for (int i=2;i<8;i++) if (buf[i]) return finish(r,out,DENIED);
        for (int i=0;i<8;i++) if (buf[i+8]!=expected[i]) return finish(r,out,DENIED);
        uint8_t frame[8]={0xa2,3,0xe1,0x10,type2_cc_size(r->t2_last),0};
        uint16_t crc=crc_a(frame,6);
        frame[6]=(uint8_t)crc;
        frame[7]=crc>>8;
        r->t2_expected=0;
        send_frame(r,TYPE2,frame,8,0,r->started);
        return;
    }
    if (r->command==CARD_IDENTIFY) {
        r->t2_last=user_end(buf);
        return identity_reply(r,out,1,buf);
    }
    if (r->command==T2_INFO) {
        if (r->t2_legacy) {
            for (int i=0;i<7;i++)
                if (buf[i+(i>=3)]!=r->card[4+i]) return finish(r,out,WRONG_CARD);
            for (int i=0;i<8;i++) buf[i]=0;
            r->t2_last=15;
        } else r->t2_last=user_end(buf);
        if (!r->t2_last) return finish(r,out,WRONG_CARD);
        buf[8]=r->t2_last;
        n=9;
    }
    out->size=encode(out->bytes,RESPONSE,r->seq,r->command,buf,n);
    r->phase=IDLE;
}

void classic_start(mfrc522 *r, uint16_t seq, uint16_t cmd, const uint8_t *args,
                   uint32_t now, void *output) {
    unsigned block=args[0];
    unsigned sector=block<128 ? block/4 : 32+(block-128)/16;
    unsigned limit=r->card[2]==8 ? 64 : r->card[2]==0x18 ? 256 :
                   r->card[2]==9 ? 20 : 0;
    r->command=cmd;
    r->seq=seq;
    r->started=now;
    if (!r->selected) return finish(r,output,NEED_AUTH);
    if (block>=limit) return finish(r,output,WRONG_CARD);
    int value=cmd>=CLASSIC_INCREMENT && cmd<=CLASSIC_TRANSFER;
    int ready=r->transfer_ready;
    r->transfer_ready=0;
    if (value) {
        if (!classic_data_block(block)) return finish(r,output,DENIED);
        if (!r->authenticated || r->sector!=sector || !(read_reg(r,8)&8))
            return finish(r,output,NEED_AUTH);
        if (cmd==CLASSIC_TRANSFER && !ready) return finish(r,output,NEED_AUTH);
        uint8_t op=cmd==CLASSIC_INCREMENT ? 0xc1 : cmd==CLASSIC_DECREMENT ? 0xc0 :
                   cmd==CLASSIC_RESTORE ? 0xc2 : 0xb0;
        if (cmd!=CLASSIC_TRANSFER) {
            for (unsigned i=0;i<4;i++)
                r->write_frame[i]=cmd==CLASSIC_RESTORE ? 0 : args[i+1];
            uint16_t check=crc_a(r->write_frame,4);
            r->write_frame[4]=(uint8_t)check;
            r->write_frame[5]=check>>8;
        }
        uint8_t frame[4]={op,block};
        uint16_t check=crc_a(frame,2);
        frame[2]=(uint8_t)check;
        frame[3]=check>>8;
        send_frame(r,cmd==CLASSIC_TRANSFER ? TRANSFER_ACK : VALUE_ADDRESS,frame,4,0,now);
        return;
    }
    int writing=cmd==CLASSIC_WRITE;
    if (writing && !classic_data_block(block)) return finish(r,output,DENIED);
    if (cmd==CLASSIC_ACCESS || cmd==CLASSIC_REKEY) {
        if (!r->authenticated || r->sector!=sector || !(read_reg(r,8)&8))
            return finish(r,output,NEED_AUTH);
        r->trailer=block|(block<128 ? 3 : 15);
        if (cmd==CLASSIC_REKEY) memcpy(r->write_frame,args+1,16);
        block=r->trailer;
    }
    if (cmd==CLASSIC_READ || writing || cmd==CLASSIC_ACCESS || cmd==CLASSIC_REKEY) {
        if (!r->authenticated || r->sector!=sector || !(read_reg(r,8)&8))
            return finish(r,output,NEED_AUTH);
        if (writing) {
            // The UART parser releases the request before the first ACK arrives.
            for (unsigned i=0;i<16;i++) r->write_frame[i]=args[i+1];
            uint16_t check=crc_a(r->write_frame,16);
            r->write_frame[16]=(uint8_t)check;
            r->write_frame[17]=check>>8;
        }
        uint8_t frame[4]={writing ? 0xa0 : 0x30,block};
        uint16_t crc=crc_a(frame,2);
        frame[2]=crc;
        frame[3]=crc>>8;
        send_frame(r,writing ? WRITE_ADDRESS : READING,frame,4,0,now);
        return;
    }
    if (args[1]!=0x60 && args[1]!=0x61) return finish(r,output,DENIED);
    r->auth_mask=args[1]==0x60 ? 1 : 2;
    r->sector=sector;
    r->authenticated=0;
    write_reg(r,CMD,0);
    write_reg(r,IRQ,0x7f);
    write_reg(r,LEVEL,0x80);
    write_reg(r,FRAMING,0);
    write_reg(r,FIFO,args[1]);
    write_reg(r,FIFO,block);
    for (unsigned i=2;i<8;i++) write_reg(r,FIFO,args[i]);
    // The final four UID bytes follow the six key bytes in MFAuthent.
    for (unsigned i=0;i<4;i++) write_reg(r,FIFO,r->card[r->card[3]+i]);
    write_reg(r,CMD,0x0e);
    r->phase=AUTH;
}

// Fixed slots: REQA, three anticollision/select pairs, HLTA, silent REQA,
// WUPA and three further pairs. A skipped cascade leaves a zero slot.
static void iso_record(mfrc522 *r,unsigned age,const uint8_t *data,unsigned n) {
    uint8_t *slot=r->iso+4+7*r->iso_step;
    slot[0]=1;
    slot[1]=age>255 ? 255 : age;
    for (unsigned i=0;i<n;i++) slot[2+i]=data[i];
}

// Inventory and targeted selection share the same bit-oriented search.
// iso[0..3] are count, truncated, UID collisions and ATQA collisions.
// Each entry is SAK, UID length and ten zero-padded UID bytes.
static RF_CODE void next_prefix(mfrc522 *r,uint32_t now) {
    unsigned full=r->known/8,partial=r->known%8;
    uint8_t f[9]={0x93+2*r->level,0};
    if (r->known==32) {
        f[1]=0x70;
        memcpy(f+2,r->block,5);
        unsigned crc=crc_a(f,7);
        f[7]=crc; f[8]=crc>>8;
        send_frame(r,SELECTED,f,9,0,now);
    } else {
        unsigned n=full+(partial!=0);
        f[1]=((2+full)<<4)|partial;
        memcpy(f+2,r->block,n);
        write_reg(r,0x0e,0); // Clear ValuesAfterColl before every partial frame.
        send_frame(r,SERIAL,f,2+n,partial*0x11,now);
    }
}

static RF_CODE void inventory_step(mfrc522 *r,reply *out,uint32_t now,unsigned age,unsigned irq) {
    int targeted=r->command==CARD_SELECT;
    if (!(irq&0x23) && age<(r->timeout_ms ? r->timeout_ms : 40)) return;
    uint8_t *t=r->inv_trace;
    // Keep the first thirteen exchanges and the latest one on overflow.
    if (t[0]<14) ++t[0];
    else if (t[3]<255) ++t[3];
    uint8_t *p=t+4+8*(t[0]-1);
    p[0]=r->phase==ATQA ? 1 : r->phase==SERIAL ? 2 : r->phase==SELECTED ? 3 : 4;
    p[1]=r->phase==ATQA ? 0 : r->level+1;
    p[2]=r->phase==SERIAL ? 0x20+16*(r->known/8)+r->known%8 : r->phase==SELECTED ? 0x70 : 0;
    p[3]=irq;
    p[4]=read_reg(r,ERR);
    p[5]=read_reg(r,0x0e);
    p[6]=read_reg(r,LEVEL);
    p[7]=read_reg(r,FRAMING);
    unsigned err=p[4];
    int collision=(err&8)!=0;
    if (r->fault) return finish(r,out,BUS_ERROR);
    if ((err&0xd3) || ((irq&2) && !collision)) return finish(r,out,BAD_FRAME);
    if (!(irq&0x20) && !collision) {
        if (!(irq&1)) {
            if (age>=(r->timeout_ms ? r->timeout_ms : 40)) finish(r,out,TIMEOUT);
            return;
        }
        if (r->phase==LIST_HALT) {
            if (read_reg(r,LEVEL)) return finish(r,out,BAD_FRAME);
            uint8_t req=0x26; // Leave all previously enumerated cards in HALT.
            send_frame(r,ATQA,&req,1,7,now);
            return;
        }
        if (r->phase==ATQA) return finish(r,out,targeted ? (r->iso[0] ? WRONG_CARD : ABSENT) : 0);
        return finish(r,out,TIMEOUT);
    }
    unsigned n=p[6];
    if (n>64) return finish(r,out,BAD_FRAME);
    if (r->phase==ATQA) {
        // Different ATQA values may collide before the UID search starts.
        if (collision) ++r->iso[3];
        else if (n!=2 || (read_reg(r,CONTROL)&7)) return finish(r,out,BAD_FRAME);
        if (r->iso[0]==8) {
            if (targeted) return finish(r,out,WRONG_CARD);
            r->iso[1]=1;
            return finish(r,out,0);
        }
        memset(r->card,0,sizeof r->card);
        r->level=0;
    } else if (r->phase==SERIAL) {
        unsigned pos=40;
        if (collision) {
            unsigned reg=p[5];
            pos=reg&31;
            if (!pos) pos=32;
            if ((reg&32) || pos<=r->known) return finish(r,out,COLLISION);
            ++r->iso[2];
        }
        unsigned first=r->known/8;
        unsigned limit=collision ? pos-1 : 40;
        if ((!collision && (n!=5-first || (read_reg(r,CONTROL)&7))) ||
            (limit>r->known && (first+n)*8<limit)) return finish(r,out,BAD_FRAME);
        // RxAlign places new bits above the known low bits of the first byte.
        for (unsigned i=first;i<(limit+7)/8 && i<first+n;++i) {
            unsigned keep=i==first ? (1u<<(r->known%8))-1 : 0;
            r->block[i]=(r->block[i]&keep)|(read_reg(r,FIFO)&~keep);
        }
        if (r->fault) return finish(r,out,BUS_ERROR);
        if (collision) {
            unsigned byte=(pos-1)/8,bit=(pos-1)%8;
            unsigned choose=1;
            if (targeted && r->target[0]>=3*r->level+4) {
                unsigned offset=3*r->level;
                int ct=r->target[0]>offset+4;
                unsigned value=ct && !byte ? 0x88 : r->target[1+offset+byte-ct];
                choose=(value>>bit)&1;
            }
            r->block[byte]=(r->block[byte]&((1u<<bit)-1))|(choose<<bit);
            r->known=pos;
            if (pos==32) r->block[4]=r->block[0]^r->block[1]^r->block[2]^r->block[3];
        } else {
            if (r->block[0]^r->block[1]^r->block[2]^r->block[3]^r->block[4])
                return finish(r,out,BAD_FRAME);
            r->known=32;
        }
        next_prefix(r,now);
        return;
    } else if (r->phase==SELECTED) {
        if (collision || n!=3 || (read_reg(r,CONTROL)&7)) return finish(r,out,BAD_FRAME);
        uint8_t sak[3];
        for (int i=0;i<3;i++) sak[i]=read_reg(r,FIFO);
        if (crc_a(sak,3)) return finish(r,out,BAD_FRAME);
        int more=(sak[0]&4)!=0;
        if ((more && r->level==2) || (r->level<2 && more!=(r->block[0]==0x88)))
            return finish(r,out,BAD_FRAME);
        for (int i=more;i<4;i++) r->card[4+r->card[3]++]=r->block[i];
        if (!more) {
            r->card[2]=sak[0];
            for (int i=0;i<r->iso[0];i++)
                if (!memcmp(r->iso+5+i*12,r->card+3,11)) return finish(r,out,COLLISION);
            if (targeted && r->target[0]==r->card[3] &&
                !memcmp(r->card+4,r->target+1,r->card[3])) {
                memset(r->iso+4,0,96);
                memcpy(r->iso+4,r->card+2,12);
                r->iso[0]=r->selected=1;
                return finish(r,out,0);
            }
            // A stronger PICC may have masked the requested UID entirely.
            if (targeted) {
                t[1]|=2;
                ++t[2];
            }
            memcpy(r->iso+4+12*r->iso[0],r->card+2,12);
            ++r->iso[0];
            uint8_t halt[]={0x50,0,0x57,0xcd};
            send_frame(r,LIST_HALT,halt,4,0,now);
            return;
        }
        ++r->level;
    } else return finish(r,out,BAD_FRAME);
    r->known=0;
    memset(r->block,0,5);
    next_prefix(r,now);
}

RF_CODE void reader_step(mfrc522 *r, uint32_t now, void *output) {
    reply *out=output;
#if RFID_ENABLE_ENGINEERING
    if (lab_tick(r,out,now)) return;
#endif
    uint32_t age=now-r->started;
    if (!r->phase) {
        if (r->authenticated && age>=5000) {
            write_reg(r,8,0);
            r->selected=r->authenticated=0;
        }
        return;
    }
    if (r->fault) return finish(r,out,BUS_ERROR);
    if (r->phase==RESET_LOW) {
        if (age<2) return;
        if (r->bus.reset) r->bus.reset(r->bus.context,0);
        else write_reg(r,CMD,0x0f);
        r->phase=RESET_WAIT;
        r->started=now;
        return;
    }
    if (r->phase==RESET_WAIT) {
        if (age<50) return;
        r->version=read_reg(r,VERSION);
        if (!r->version || r->version==255) return finish(r,out,MISSING);
        if (read_reg(r,CMD)&0x10) {
            if (age>=100) finish(r,out,BUS_ERROR);
            return;
        }
        if ((r->command==CARD_LIST || r->command==CARD_SELECT) && (r->inv_trace[1]&1))
            write_reg(r,0x26,(read_reg(r,0x26)&0x8f)|0x30);
        else if (r->timeout_ms && r->gain<=7)
            write_reg(r,0x26,(read_reg(r,0x26)&0x8f)|(r->gain<<4));
        write_reg(r,TX_ASK,0x40);
        write_reg(r,TX_CONTROL,read_reg(r,TX_CONTROL)|3);
        if ((read_reg(r,TX_CONTROL)&3)!=3) return finish(r,out,BUS_ERROR);
        // Active-low IRQ on Rx, error or timer. 13.56 MHz / 3390 = 4 kHz.
        write_reg(r,IRQ_ENABLE,0xa3);
        write_reg(r,0x2a,0x86);
        write_reg(r,0x2b,0x9e);
        // Preserve the default 25 ms hardware timer and 15 ms host margin.
        unsigned ticks=r->timeout_ms ? (r->timeout_ms-15)*4 : 100;
        write_reg(r,0x2c,ticks>>8);
        write_reg(r,0x2d,ticks&255);
        if (r->command!=CARD_IDENTIFY && r->command!=CARD_SCAN && r->command!=ISO_SESSION && r->command!=CARD_LIST && r->command!=CARD_SELECT) return finish(r,out,0);
        r->phase=FIELD_WAIT;
        r->started=now;
        return;
    }
    if (r->phase==FIELD_WAIT) {
        if (age>=6) {
            uint8_t wake=r->command==ISO_SESSION ? 0x26 : 0x52;
            send_frame(r,ATQA,&wake,1,7,now);
        }
        return;
    }
    // Fall back to polling if an edge was lost.
    if (age<4 && r->bus.interrupt && !r->bus.interrupt(r->bus.context)) return;
    unsigned irq=read_reg(r,IRQ);
    if (r->phase==AUTH) {
        if (!(irq&0x13) && age<50) return;
        if (!(irq&0x10) || (irq&2) || !(read_reg(r,8)&8))
            return finish(r,out,AUTH_FAILED);
        r->authenticated=1;
        return finish(r,out,0);
    }
    if (r->command==CARD_LIST || r->command==CARD_SELECT)
        return inventory_step(r,out,now,age,irq);
    if (irq&2) return finish(r,out,(read_reg(r,ERR)&8) ? COLLISION : BAD_FRAME);
    if (r->phase==HALT_WAIT || r->phase==HALTED_REQ) {
        if (irq&0x20) return finish(r,out,BAD_FRAME);
        if (!(irq&1)) {
            if (age>=(r->timeout_ms ? r->timeout_ms : 40)) finish(r,out,TIMEOUT);
            return;
        }
        if (read_reg(r,LEVEL)) return finish(r,out,BAD_FRAME);
        iso_record(r,age,0,0);
        int halted=r->phase==HALT_WAIT;
        uint8_t command=halted ? 0x26 : 0x52;
        ++r->iso_step;
        send_frame(r,halted ? HALTED_REQ : ATQA,&command,1,7,now);
        return;
    }
    // Only the operand phase completes silently. Require the hardware timer,
    // never a host or software timeout, before allowing a single Transfer.
    if (r->phase==VALUE_OPERAND && (irq&1) && !(irq&0x20)) {
        r->transfer_ready=1;
        return finish(r,out,0);
    }
    if (!(irq&0x20)) {
        if ((irq&1) || age>=(r->timeout_ms ? r->timeout_ms : 40))
            finish(r,out,(irq&1) && r->phase==ATQA ? ABSENT : TIMEOUT);
        return;
    }
    unsigned n=read_reg(r,LEVEL);
    if (r->phase==TYPE2) return type2_result(r,out,n);
    if (r->phase==WRITE_ADDRESS || r->phase==WRITE_DATA ||
        r->phase==VALUE_ADDRESS || r->phase==VALUE_OPERAND || r->phase==TRANSFER_ACK) {
        if (n!=1 || (read_reg(r,CONTROL)&7)!=4) return finish(r,out,BAD_FRAME);
        if ((read_reg(r,FIFO)&15)!=0xa) return finish(r,out,DENIED);
        if (r->phase==VALUE_ADDRESS) {
            send_frame(r,VALUE_OPERAND,r->write_frame,6,0,now);
            return;
        }
        if (r->phase==VALUE_OPERAND) r->transfer_ready=1;
        if (r->phase!=WRITE_ADDRESS) return finish(r,out,0);
        send_frame(r,WRITE_DATA,r->write_frame,sizeof r->write_frame,0,now);
        return;
    }
    if (r->phase==READING) {
        if (n==1 && (read_reg(r,CONTROL)&7)==4) return finish(r,out,DENIED);
        if (n!=18 || (read_reg(r,CONTROL)&7)) return finish(r,out,BAD_FRAME);
        uint8_t data[18];
        for (unsigned i=0;i<18;i++) data[i]=read_reg(r,FIFO);
        if (r->fault || crc_a(data,18)) return finish(r,out,BAD_FRAME);
        if (r->command==CLASSIC_REKEY || r->command==CLASSIC_ACCESS) {
            uint8_t codes[4];
            if (!classic_conditions(data+6,codes)) return finish(r,out,0x307);
            if (r->command==CLASSIC_REKEY) {
                // Compare all four control bytes from the caller's snapshot.
                if (classic_key_writer(codes[3])!=r->auth_mask || memcmp(data+6,r->write_frame+6,4))
                    return finish(r,out,DENIED);
                uint16_t crc=crc_a(r->write_frame,16);
                r->write_frame[16]=crc;
                r->write_frame[17]=crc>>8;
                uint8_t f[4]={0xa0,r->trailer};
                crc=crc_a(f,2);
                f[2]=crc;
                f[3]=crc>>8;
                send_frame(r,WRITE_ADDRESS,f,4,0,now);
                return;
            }
            out->size=encode(out->bytes,RESPONSE,r->seq,r->command,data+6,4);
        } else out->size=encode(out->bytes,RESPONSE,r->seq,r->command,data,16);
        r->phase=IDLE;
        return;
    }
    if (n!=(r->phase==ATQA ? 2 : r->phase==SERIAL ? 5 : 3) ||
        (read_reg(r,CONTROL)&7)) return finish(r,out,BAD_FRAME);
    uint8_t buf[9];
    for (unsigned i=0;i<n;i++) buf[i]=read_reg(r,FIFO);
    int iso=r->command==ISO_SESSION;
    if (r->fault) return finish(r,out,BUS_ERROR);
    if (r->phase==ATQA) {
        if (iso) {
            iso_record(r,age,buf,2);
            ++r->iso_step;
        }
        r->card[0]=buf[0];
        r->card[1]=buf[1];
    } else if (r->phase==SERIAL) {
        if (buf[0]^buf[1]^buf[2]^buf[3]^buf[4]) return finish(r,out,BAD_FRAME);
        if (iso) {
            iso_record(r,age,buf,5);
            ++r->iso_step;
        }
        for (int i=4;i>=0;i--) r->block[i]=buf[i+2]=buf[i];
        buf[0]=0x93+2*r->level;
        buf[1]=0x70;
        uint16_t crc=crc_a(buf,7);
        buf[7]=(uint8_t)crc;
        buf[8]=crc>>8;
        send_frame(r,SELECTED,buf,9,0,now);
        return;
    } else {
        if (crc_a(buf,3)) return finish(r,out,BAD_FRAME);
        int more=(buf[0]&4)!=0;
        if (more && (r->level==2 || r->block[0]!=0x88)) return finish(r,out,BAD_FRAME);
        if (iso) {
            if (!more && r->level<2 && r->block[0]==0x88) return finish(r,out,BAD_FRAME);
            iso_record(r,age,buf,3);
            if (more) ++r->iso_step;
        }
        for (int i=more;i<4;i++) r->card[4+r->card[3]++]=r->block[i];
        if (!more) {
            r->selected=1;
            r->card[2]=buf[0];
            if (r->command==CARD_IDENTIFY && !buf[0] && r->card[3]==7) {
                uint8_t probe[3]={0x60};
                uint16_t crc=crc_a(probe,1);
                probe[1]=crc;
                probe[2]=crc>>8;
                r->t2_legacy=0;
                r->t2_expected=8;
                send_frame(r,TYPE2,probe,3,0,now);
                return;
            }
            if (iso && r->iso_step<7) {
                for (int i=0;i<14;i++) {
                    r->iso_first[i]=r->card[i];
                    r->card[i]=0;
                }
                r->selected=r->level=0;
                r->iso_step=7;
                uint8_t halt[]={0x50,0,0,0};
                uint16_t crc=crc_a(halt,2);
                halt[2]=crc;
                halt[3]=crc>>8;
                send_frame(r,HALT_WAIT,halt,4,0,now);
                return;
            }
            if (iso) for (int i=0;i<14;i++)
                if (r->card[i]!=r->iso_first[i]) return finish(r,out,WRONG_CARD);
            return finish(r,out,0);
        }
        ++r->level;
    }
    buf[0]=0x93+2*r->level;
    buf[1]=0x20;
    send_frame(r,SERIAL,buf,2,0,now);
}
