#include "lab.h"
#include "rfid_lab.h"
#if RFID_ENABLE_ENGINEERING
#ifdef __XTENSA__
#define CODE __attribute__((section(".irom0.text")))
#else
#define CODE
#endif
enum { TASK=255, SOFT_RESET=1, SIGNATURE, CRC_WAIT, LEASE_MS=15000 };
static CODE void put(uint8_t *p,uint32_t v) {
    for (unsigned i=0;i<4;i++) p[i]=v>>(8*i);
}
static CODE int respond(reply *out,unsigned seq,unsigned cmd,unsigned err,const uint8_t *p,unsigned n) {
    uint8_t code[2]={err,err>>8};
    out->size=seq ? encode(out->bytes,err ? ERROR_RESPONSE : RESPONSE,seq,cmd,err ? code : p,err ? 2 : n) : 0;
    return 1;
}
CODE void lab_finish(mfrc522 *r,reply *out,unsigned err) {
    if (err || r->command==LAB_END) {
        r->lease=0;
        r->tracing=r->trace_count=0;
        r->trace_dropped=0;
    }
    r->lab_failed=err!=0;
    r->phase=0;
    if (r->command==LAB_SELF) {
        respond(out,r->seq,r->command,err ? err : r->lab_error,r->signature,64);
    } else respond(out,r->seq,r->command,err,0,0);
}
static CODE void idle(mfrc522 *r) {
    write_reg(r,1,0);
    write_reg(r,10,128);
}
static CODE void self_done(mfrc522 *r,uint32_t now,unsigned error) {
    r->lab_error=error;
    // Do a complete normal initialization even for a timed-out self test.
    reader_start(r,r->seq,LAB_SELF,now);
}
CODE int lab_tick(mfrc522 *r,reply *out,uint32_t now) {
    if (!r->phase && r->lease && !out->size && now-r->last_lab>=LEASE_MS) {
        reader_start(r,0,LAB_END,now);
        return 1;
    }
    if (r->phase!=TASK) return 0;
    unsigned age=now-r->started;
    if (r->lab_step==CRC_WAIT) {
        uint8_t data[2]={0};
        unsigned error=0;
        if (read_reg(r,5)&4) {
            data[0]=read_reg(r,0x22);
            data[1]=read_reg(r,0x21);
        } else if (age<50 && !r->fault) return 1;
        else error=RFID_LAB_TIMEOUT;
        idle(r);
        write_reg(r,0x11,r->signature[0]);
        r->phase=0;
        return respond(out,r->seq,r->command,r->fault ? 0x102 : error,data,2);
    }
    if (r->lab_step==SOFT_RESET && age>=50 && !(read_reg(r,1)&16)) {
        idle(r);
        for (int i=0;i<25;i++) write_reg(r,9,0);
        write_reg(r,1,1); // Mem: clear the internal 25-byte buffer
        write_reg(r,0x36,9);
        write_reg(r,9,0);
        write_reg(r,1,3);
        r->lab_step=SIGNATURE;
        r->started=now;
        return 1;
    }
    if (r->lab_step==SIGNATURE && read_reg(r,10)==64) {
        write_reg(r,1,0);
        for (int i=0;i<64;i++) r->signature[i]=read_reg(r,9);
        write_reg(r,0x36,0);
        self_done(r,now,r->fault ? 0x102 : 0);
    } else if (age>=120 || r->fault) self_done(r,now,r->fault ? 0x102 : RFID_LAB_TIMEOUT);
    return 1;
}

static CODE unsigned diagnostic(mfrc522 *r,unsigned cmd,const uint8_t *p,unsigned n,
                                uint8_t *data,unsigned *len,uint32_t now) {
    unsigned level;
    switch (cmd) {
    case LAB_CONTROL: {
        if (n!=5) break;
        unsigned a=get16(p+1),b=get16(p+3);
        switch (p[0]) {
        case RFID_LAB_STATUS:
            if (a || b) return RFID_LAB_DENIED;
            break;
        case RFID_LAB_RF:
            if (a>1 || b) return RFID_LAB_DENIED;
            write_reg(r,0x14,(read_reg(r,0x14)&~3u)|(a ? 3 : 0));
            break;
        case RFID_LAB_START: case RFID_LAB_REPEAT:
            if (a>4095 || !b) return RFID_LAB_DENIED;
            write_reg(r,12,128);
            write_reg(r,4,1);
            write_reg(r,0x2a,(a>>8)|(p[0]==RFID_LAB_REPEAT ? 16 : 0));
            write_reg(r,0x2b,a);
            write_reg(r,0x2c,b>>8);
            write_reg(r,0x2d,b);
            write_reg(r,12,64);
            break;
        case RFID_LAB_STOP:
            if (a || b) return RFID_LAB_DENIED;
            write_reg(r,12,128);
            break;
        case RFID_LAB_ENABLE: case RFID_LAB_CLEAR: {
            if (a>127 || (b&~0x14u)) return RFID_LAB_DENIED;
            if (p[0]==RFID_LAB_CLEAR) {
                write_reg(r,4,a);
                write_reg(r,5,b);
            } else {
                write_reg(r,2,(read_reg(r,2)&128)|a);
                write_reg(r,3,(read_reg(r,3)&128)|b);
            }
            break;
        }
        default: return RFID_LAB_DENIED;
        }
        const uint8_t regs[]={0x14,0x2a,0x2b,0x2c,0x2d,0x2e,0x2f,2,3,4,5,7};
        for (unsigned i=0;i<sizeof regs;i++) data[i]=read_reg(r,regs[i]);
        data[12]=r->bus.irq_active ? r->bus.irq_active(r->bus.context) : 255;
        *len=13;
        if (p[0]==RFID_LAB_RF && (data[0]&3)!=(a ? 3 : 0)) return RFID_LAB_VERIFY;
        if (p[0]==RFID_LAB_ENABLE && ((data[7]&127)!=a || (data[8]&20)!=b)) return RFID_LAB_VERIFY;
        if ((p[0]==RFID_LAB_START || p[0]==RFID_LAB_REPEAT) &&
            (data[1]!=((a>>8)|(p[0]==RFID_LAB_REPEAT ? 16 : 0)) ||
             data[2]!=(a&255) || data[3]!=(b>>8) || data[4]!=(b&255))) return RFID_LAB_VERIFY;
        return 0;
    }
    case LAB_TRACE:
        if (n!=1) break;
        if (p[0]==255) {
            r->trace_start=r->bus.micros ? r->bus.micros() : 0;
            r->trace_dropped=r->trace_count=0;
            r->tracing=1;
            return 0;
        }
        if (p[0]>=6) break;
        r->tracing=0;
        put(data,(r->trace_dropped<<8)|r->trace_count);
        for (unsigned i=0;i<60;i++) {
            unsigned entry=p[0]*10+i/6;
            data[4+i]=entry<r->trace_count ? r->trace[entry][i%6] : 0;
        }
        *len=64;
        return 0;
    case LAB_KEEP: if (!n) return 0; break;
    case LAB_SNAPSHOT:
        if (n) break;
        for (unsigned i=0;i<64;i++) data[i]=rfid_lab_readable(i) ? read_reg(r,i) : 0;
        *len=64;
        return 0;
    case LAB_READ:
        if (n!=1 || !rfid_lab_readable(p[0])) break;
        data[0]=read_reg(r,p[0]);
        *len=1;
        return 0;
    case LAB_MODIFY: {
        if (n!=3 || !p[1] || (p[1]&~rfid_lab_mask(p[0])) || (p[2]&~p[1])) break;
        uint8_t v=(read_reg(r,p[0])&~p[1])|p[2];
        write_reg(r,p[0],v);
        data[0]=read_reg(r,p[0]);
        *len=1;
        return ((data[0]^v)&p[1]) ? RFID_LAB_VERIFY : 0;
    }
    case LAB_FLUSH:
        if (n) break;
        idle(r);
        return read_reg(r,10) ? RFID_LAB_FIFO : 0;
    case LAB_FIFO_WRITE:
        level=read_reg(r,10);
        if (!n || n+level>64) return RFID_LAB_FIFO;
        for (unsigned i=0;i<n;i++) write_reg(r,9,p[i]);
        return read_reg(r,10)==level+n ? 0 : RFID_LAB_FIFO;
    case LAB_FIFO_READ:
        if (n!=1 || !p[0] || p[0]>64 || p[0]>read_reg(r,10)) return RFID_LAB_FIFO;
        *len=p[0];
        for (unsigned i=0;i<*len;i++) data[i]=read_reg(r,9);
        return 0;
    case LAB_CRC:
        if (!n || n>64) break;
        if (read_reg(r,10)) return RFID_LAB_FIFO;
        r->signature[0]=read_reg(r,0x11);
        idle(r);
        write_reg(r,0x11,0x3d); // CRC-A, preset 6363
        write_reg(r,5,4);
        for (unsigned i=0;i<n;i++) write_reg(r,9,p[i]);
        write_reg(r,1,3);
        r->lab_step=CRC_WAIT;
        r->phase=TASK;
        r->started=now;
        return 0;
    case LAB_SELF:
        if (n) break;
        if (read_reg(r,10)) return RFID_LAB_FIFO;
        write_reg(r,1,15);
        r->lab_step=SOFT_RESET;
        r->phase=TASK;
        r->started=now;
        return 0;
    case LAB_SPI: {
        if (n!=2 || !p[0] || p[0]>64 ||
            (p[1]!=0 && p[1]!=1 && p[1]!=2 && p[1]!=4 && p[1]!=8)) break;
        if (r->bus.speed) r->bus.speed(p[1]);
        unsigned errors=0,min=~0u,max=0,total=0;
        for (unsigned i=0;i<p[0];i++) {
            uint32_t t=r->bus.micros ? r->bus.micros() : 0;
            r->fault=0;
            unsigned v=read_reg(r,0x37);
            unsigned us=r->bus.micros ? r->bus.micros()-t : 0;
            if (v!=r->version || r->fault) errors++;
            if (us<min) min=us;
            if (us>max) max=us;
            total+=us;
        }
        if (r->bus.speed) r->bus.speed(0);
        r->fault=0;
        put(data,errors);put(data+4,min);put(data+8,max);put(data+12,total);
        *len=16;
        return 0;
    }
    }
    return RFID_LAB_DENIED;
}
CODE int lab_dispatch(reply *out,const uint8_t *f) {
    mfrc522 *r=out->reader;
    unsigned cmd=get16(f+6),seq=get16(f+4),n=get16(f+8);
    if (cmd<LAB_BEGIN || cmd>LAB_TRACE) {
        // While recovery is pending only an explicit reset or a new session may
        // access the reader. Board inspection remains available.
        if (r->lab_failed && cmd>=READER_RESET && cmd<CFG_GET &&
            cmd!=READER_RESET && cmd!=READER_VERSION)
            return respond(out,seq,cmd,0x102,0,0);
        if (r->lease && cmd!=PING && cmd!=DEVICE_INFO && cmd!=LED_GET)
            return respond(out,seq,cmd,RFID_LAB_BUSY,0,0);
        return 0;
    }
    if (n<4) return respond(out,seq,cmd,RFID_LAB_SESSION,0,0);
    uint32_t token=get16(f+10)|((uint32_t)get16(f+12)<<16);
    if (cmd==LAB_BEGIN && r->lease) return respond(out,seq,cmd,RFID_LAB_BUSY,0,0);
    if (!token || (cmd!=LAB_BEGIN && token!=r->lease))
        return respond(out,seq,cmd,RFID_LAB_SESSION,0,0);
    r->last_lab=out->now;
    if (cmd==LAB_BEGIN || cmd==LAB_END) {
        if (n!=4) return respond(out,seq,cmd,RFID_LAB_DENIED,0,0);
        r->lease=token;
        reader_start(r,seq,cmd,out->now);
        return 1;
    }
    r->fault=0;
    uint8_t data[64];
    unsigned len=0;
    // GUI refreshes must not consume the trace buffer.
    unsigned paused=r->tracing && cmd==LAB_SNAPSHOT;
    if (paused) r->tracing=0;
    unsigned err=diagnostic(r,cmd,f+14,n-4,data,&len,out->now);
    if (paused) r->tracing=1;
    if (r->phase==TASK) {
        r->seq=seq;
        r->command=cmd;
        return 1;
    }
    return respond(out,seq,cmd,r->fault ? 0x102 : err,data,len);
}
#endif
