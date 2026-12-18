#include "drivers/mfrc522.h"
#include "wire.h"

enum { IDLE, RESET_LOW, RESET_WAIT, FIELD_WAIT, ATQA, SERIAL, SELECTED, AUTH, READING, WRITE_ADDRESS, WRITE_DATA,
       VALUE_ADDRESS, VALUE_OPERAND, TRANSFER_ACK, TYPE2 };
enum { CMD=1, IRQ_ENABLE=2, IRQ=4, ERR=6, FIFO=9, LEVEL=10, CONTROL=12,
       FRAMING=13, TX_CONTROL=0x14, TX_ASK=0x15, VERSION=0x37 };
enum { MISSING=0x101, BUS_ERROR=0x102, ABSENT=0x201, COLLISION=0x203,
       TIMEOUT=0x204, BAD_FRAME=0x205 };

static uint8_t transfer(mfrc522 *r, uint8_t address, uint8_t value) {
    uint8_t result=0;
    if (!r->fault && !r->bus.exchange(r->bus.context,address,value,&result))
        r->fault=1;
    return result;
}

static uint8_t read_reg(mfrc522 *r, unsigned reg) {
    return transfer(r,0x80 | (reg<<1),0);
}

static void write_reg(mfrc522 *r, unsigned reg, uint8_t value) {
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

void reader_start(mfrc522 *r, uint16_t seq, uint16_t cmd, uint32_t now) {
    r->seq=seq;
    r->command=cmd;
    r->started=now;
    r->transfer_ready=0;
    r->t2_last=0;
    r->phase=RESET_LOW;
    r->fault=0;
    r->selected=r->authenticated=0;
    r->level=0;
    for (unsigned i=0;i<sizeof r->card;i++) r->card[i]=0;
    if (r->bus.reset) r->bus.reset(r->bus.context,1);
}

static void finish(mfrc522 *r, reply *out, unsigned error) {
    if (r->phase>=ATQA) write_reg(r,CMD,0);
    if (r->fault) error=BUS_ERROR;
    if (error) {
        r->transfer_ready=0;
        r->selected=r->authenticated=0;
        write_reg(r,8,0);
    }
    uint8_t code[2]={(uint8_t)error,(uint8_t)(error>>8)};
    int scan=r->command==CARD_SCAN;
    out->size=encode(out->bytes,error ? ERROR_RESPONSE : RESPONSE,r->seq,r->command,
        error ? code : scan ? r->card : &r->version,error ? 2 : scan ? 14 : r->command>=CLASSIC_AUTH ? 0 : 1);
    r->phase=IDLE;
}

enum { AUTH_FAILED=0x301, DENIED=0x302, NEED_AUTH=0x304, WRONG_CARD=0x305 };

// Last writable user page. Never infer capacity from ATQA/SAK alone.
static unsigned user_end(const uint8_t *v) {
    if (v[0] || v[1]!=4 || v[4]!=1 || v[5] || v[7]!=3) return 0;
    if (v[2]==4 && v[3]==2)
        return v[6]==0x0f ? 39 : v[6]==0x11 ? 129 : v[6]==0x13 ? 225 : 0;
    if (v[2]==3 && (v[3]==1 || v[3]==2))
        return v[6]==0x0b ? 15 : v[6]==0x0e ? 35 : 0;
    return 0;
}

void type2_start(mfrc522 *r, uint16_t seq, uint16_t cmd, const uint8_t *a,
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
    case T2_SIGNATURE:
        f[0]=0x3c; r->t2_expected=32;
        break;
    default: return finish(r,out,DENIED);
    }
    uint16_t crc=crc_a(f,n);
    f[n]=(uint8_t)crc;
    f[n+1]=crc>>8;
    send_frame(r,TYPE2,f,n+2,0,now);
}

static void type2_result(mfrc522 *r, reply *out, unsigned n) {
    unsigned bits=read_reg(r,CONTROL)&7;
    if (n==1 && bits==4) {
        if ((read_reg(r,FIFO)&15)!=10)
            return finish(r,out,r->command==T2_AUTH ? AUTH_FAILED : DENIED);
        return finish(r,out,(r->command==T2_WRITE || (r->command==T2_INIT_CC && !r->t2_expected)) ? 0 : BAD_FRAME);
    }
    uint8_t buf[64];
    if (bits || !r->t2_expected || n!=r->t2_expected+2u || n>sizeof buf)
        return finish(r,out,BAD_FRAME);
    for (unsigned i=0;i<n;i++) buf[i]=read_reg(r,FIFO);
    if (r->fault || crc_a(buf,n)) return finish(r,out,BAD_FRAME);
    n-=2;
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
    if (cmd==CLASSIC_READ || writing) {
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

void reader_step(mfrc522 *r, uint32_t now, void *output) {
    reply *out=output;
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
        if (r->timeout_ms && r->gain<=7)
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
        if (r->command!=CARD_SCAN) return finish(r,out,0);
        r->phase=FIELD_WAIT;
        r->started=now;
        return;
    }
    if (r->phase==FIELD_WAIT) {
        if (age>=6) {
            uint8_t wake=0x52;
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
    if (irq&2) return finish(r,out,(read_reg(r,ERR)&8) ? COLLISION : BAD_FRAME);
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
        out->size=encode(out->bytes,RESPONSE,r->seq,r->command,data,16);
        r->phase=IDLE;
        return;
    }
    if (n!=(r->phase==ATQA ? 2 : r->phase==SERIAL ? 5 : 3) ||
        (read_reg(r,CONTROL)&7)) return finish(r,out,BAD_FRAME);
    uint8_t buf[9];
    for (unsigned i=0;i<n;i++) buf[i]=read_reg(r,FIFO);
    if (r->phase==ATQA) {
        r->card[0]=buf[0];
        r->card[1]=buf[1];
    } else if (r->phase==SERIAL) {
        if (buf[0]^buf[1]^buf[2]^buf[3]^buf[4]) return finish(r,out,BAD_FRAME);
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
        for (int i=more;i<4;i++) r->card[4+r->card[3]++]=r->block[i];
        if (!more) {
            r->selected=1;
            r->card[2]=buf[0];
            return finish(r,out,0);
        }
        ++r->level;
    }
    buf[0]=0x93+2*r->level;
    buf[1]=0x20;
    send_frame(r,SERIAL,buf,2,0,now);
}
