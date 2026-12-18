#include "simulator.h"
#include "boards/board_select.h"
#include <string.h>

enum { NONE, EMPTY, MISSING, COLLISION, BCC, CRC, SILENT, IO, NAK1, NAK2, LOST_ACK };

static void reset(void *ctx, int asserted) {
    simulator *s=ctx;
    if (!asserted) return;
    s->unlocked=0;
    s->value_cmd=s->ready=0;
    s->pending_block=0;
    memset(s->regs,0,sizeof s->regs);
    s->regs[0x37]=s->fault==MISSING ? 0xff : 0x92;
    s->count=s->pos=0;
}

static int valid_value(const uint8_t *v) {
    for (int i=0;i<4;i++)
        if (v[i]!=v[i+8] || (v[i]^v[i+4])!=255) return 0;
    return v[12]==v[14] && v[13]==v[15] && (v[12]^v[13])==255;
}

static uint32_t load32(const uint8_t *b) {
    return b[0] | (uint32_t)b[1]<<8 | (uint32_t)b[2]<<16 | (uint32_t)b[3]<<24;
}

static uint16_t sim_crc(const uint8_t *p, unsigned n) {
    uint16_t c=0x6363;
    while (n--) {
        uint8_t x=*p++ ^ c;
        x^=x<<4;
        c=(c>>8)^((uint16_t)x<<8)^((uint16_t)x<<3)^(x>>4);
    }
    return c;
}

static void type2_reply(simulator *s, unsigned n) {
    uint8_t *b=s->fifo;
    unsigned first=b[1], end=b[0]==0x30 ? first+3 : b[2];
    unsigned len=0;
    int ack=0;
    if (sim_crc(b,n)) { s->regs[4]=2; return; }
    switch (b[0]) {
    case 0x60:
        if (!s->storage) { s->regs[4]=1; return; }
        if (n==3) {
            uint8_t v[]={0,4,s->storage<15 ? 3 : 4,2,1,0,s->storage,3};
            memcpy(b,v,8);
            len=8;
        }
        break;
    case 0x30:
    case 0x3a:
        if (n!=(b[0]==0x30 ? 4 : 5) || (b[0]==0x3a && !s->storage)) break;
        if (first>end || end>s->last || end-first>=15) break;
        if (s->protected_tag && !s->unlocked && end>=4) break;
        len=(end-first+1)*4;
        memcpy(b,s->pages+first*4,len);
        break;
    case 0xa2:
        if (n==8 && first==3 && !s->pages[12] && b[2]==0xe1 && b[3]==0x10 && !b[5]) {
            for (int j=0;j<4;j++) s->pages[12+j]|=b[2+j];
            ack=10;
        } else if (n==8 && first>=4 && first<=s->last && (!s->protected_tag || s->unlocked)) {
            memcpy(s->pages+first*4,b+2,4);
            ack=10;
        }
        break;
    case 0x1b:
        // Synthetic credentials and PACK for the test fixture only.
        if (n==7 && s->storage && b[1]==1 && b[2]==2 && b[3]==3 && b[4]==4) {
            s->unlocked=1;
            b[0]=0xab; b[1]=0xcd; len=2;
        }
        break;
    case 0x39:
        if (n==4 && s->storage && first<=2 && (s->storage<15 || first==2)) {
            b[0]=0x56; b[1]=0x34; b[2]=0x12; len=3;
        }
        break;
    case 0x3c:
        if (n==4 && s->storage && !first) {
            for (int i=0;i<32;i++) b[i]=i;
            len=32;
        }
        break;
    }
    if (!len) {
        b[0]=ack;
        s->regs[12]=4;
        s->count=1;
        return;
    }
    uint16_t crc=sim_crc(b,len);
    b[len]=(uint8_t)crc ^ s->bad_crc;
    b[len+1]=crc>>8;
    s->count=len+2;
}

static void respond(simulator *s) {
    unsigned n=s->count;
    uint8_t *b=s->fifo;
    s->pos=s->count=0;
    if (s->fault==SILENT) return;
    s->regs[4]=0x20;
    s->regs[12]=0;
    if ((s->regs[8]&8) && ((n==4 && (b[0]==0xa0 || b[0]==0xb0 ||
        (b[0]>=0xc0 && b[0]<=0xc2))) || n==18 || n==6)) {
        uint16_t check=0x6363;
        for (unsigned i=0;i<n;i++) {
            uint8_t x=b[i]^check;
            x^=x<<4;
            check=(check>>8)^((uint16_t)x<<8)^((uint16_t)x<<3)^(x>>4);
        }
        int ok=!check;
        if (n==4) {
            ok=ok && b[1]>0 && b[1]<64 && b[1]%4!=3 && s->fault!=NAK1;
            if (b[0]==0xb0) {
                ok=ok && s->ready;
                if (ok) memcpy(s->memory[b[1]],s->transfer,16);
                s->ready=0;
                if (s->fault==LOST_ACK) { s->regs[4]=0; return; }
            } else {
                s->ready=0;
                s->value_cmd=b[0]==0xa0 ? 0 : b[0];
                if (s->value_cmd) ok=ok && valid_value(s->memory[b[1]]);
                s->pending_block=ok ? b[1] : 0;
            }
        } else if (n==6) {
            ok=ok && s->pending_block && s->value_cmd && s->fault!=NAK2;
            if (ok) {
                uint8_t *v=s->transfer;
                memcpy(v,s->memory[s->pending_block],16);
                uint32_t value=load32(v);
                if (s->value_cmd==0xc1) value+=load32(b);
                if (s->value_cmd==0xc0) value-=load32(b);
                for (int i=0;i<4;i++) {
                    v[i]=v[8+i]=(uint8_t)(value>>(8*i));
                    v[4+i]=(uint8_t)~v[i];
                }
                s->pending_block=s->value_cmd=0;
                s->ready=1;
                s->regs[4]=1;
                return;
            }
        } else {
            ok=ok && s->pending_block && s->fault!=NAK2;
            if (ok) memcpy(s->memory[s->pending_block],b,16);
            s->pending_block=0;
            if (s->fault==LOST_ACK) { s->regs[4]=0; return; }
        }
        s->regs[12]=4;
        s->count=1;
        b[0]=ok ? 10 : 0;
        return;
    }
    if (n==1 && b[0]==0x52 && s->regs[13]==0x87) {
        if (s->fault==EMPTY) { s->regs[4]=1; return; }
        b[0]=4|((s->uid_size-4)/3<<6);
        b[1]=0;
        s->count=2;
        return;
    }
    if (n==4 && b[0]==0x30 && (s->regs[8]&8)) {
        uint8_t block=b[1];
        if (block>=64) { s->regs[4]=1; return; }
        uint16_t crc=0x6363;
        for (int i=0;i<16;i++) {
            b[i]=s->memory[block][i];
            crc^=b[i];
            for (int j=0;j<8;j++) crc=(crc>>1)^((crc&1)?0x8408:0);
        }
        b[16]=crc;
        b[17]=crc>>8;
        s->count=18;
        return;
    }
    if (s->last && b[0]!=0x93 && b[0]!=0x95) {
        type2_reply(s,n);
        return;
    }
    unsigned offset=((b[0]-0x93u)/2)*3;
    if (offset+4>s->uid_size || offset>6) { s->regs[4]=1; return; }
    int more=offset+4<s->uid_size;
    if (n==2 && b[1]==0x20) {
        if (s->fault==COLLISION) { s->regs[4]=2; s->regs[6]=8; return; }
        if (more) b[0]=0x88;
        for (int i=more;i<4;i++) b[i]=offset+i-more+1;
        b[4]=b[0]^b[1]^b[2]^b[3]^(s->fault==BCC);
        s->count=5;
    } else if (n==9 && b[1]==0x70) {
        if (!more && s->last) {
            b[0]=0; b[1]=0xfe; b[2]=0x51;
            s->count=3;
            return;
        }
        b[0]=more ? 4 : 8;
        b[1]=more ? 0xda : 0xb6;
        b[2]=(more ? 0x17 : 0xdd)^(s->fault==CRC);
        s->count=3;
    }
}

static int exchange(void *ctx, uint8_t address, uint8_t value, uint8_t *result) {
    simulator *s=ctx;
    if (s->fault==IO || (address&1)) return 0;
    unsigned reg=(address>>1)&63;
    if (address&128) {
        if (reg==9 && s->pos>=s->count) return 0;
        *result=reg==9 ? s->fifo[s->pos++] : reg==10 ? s->count-s->pos : s->regs[reg];
    } else if (reg==1 && value==15) reset(ctx,1);
    else if (reg==4) s->regs[4]&=~value;
    else if (reg==10 && (value&128)) s->count=s->pos=0;
    else if (reg==9) {
        if (s->count>=64) return 0;
        s->fifo[s->count++]=value;
    } else {
        s->regs[reg]=value;
        if (reg==1 && value==14) {
            int ok=s->count==12 && (s->fifo[0]==0x60 || s->fifo[0]==0x61);
            for (int i=2;i<8;i++) ok &= s->fifo[i]==255;
            for (int i=0;i<4;i++) ok &= s->fifo[8+i]==s->uid_size-3+i;
            s->regs[8]=ok ? 8 : 0;
            s->regs[4]=0x10;
        }
        if (reg==13 && (value&128) && s->regs[1]==12) respond(s);
    }
    return 1;
}

static int pending(void *ctx) { return ((simulator*)ctx)->regs[4]!=0; }

static int np_read(void *ctx,unsigned addr,void *buf,unsigned n) {
    simulator *s=ctx;
    if (addr+n>sizeof s->flash) return 0;
    memcpy(buf,s->flash+addr,n);
    return 1;
}
static int np_erase(void *ctx,unsigned slot) {
    simulator *s=ctx;
    if (!s->budget || slot>=3) return 0;
    memset(s->flash+slot*4096,255,4096);
    return 1;
}
static int np_write(void *ctx,unsigned addr,void *buf,unsigned n) {
    simulator *s=ctx;
    if (addr+n>sizeof s->flash) return 0;
    for (unsigned i=0;i<n;i++) {
        if (s->budget==0) return 0;
        if (s->budget>0) s->budget--;
        s->flash[addr+i]&=((uint8_t *)buf)[i];
    }
    return 1;
}
static void boot(simulator *s) {
    s->budget=-1;
    np_init(&s->store,(np_io){s,np_read,np_erase,np_write});
    memset(&s->reader,0,sizeof s->reader);
    s->reader.bus=(reader_bus){s,exchange,s->store.boot.reset!=255 ? reset : NULL,
        s->store.boot.irq!=255 ? pending : NULL};
    s->reader.gain=s->store.boot.gain;
    s->reader.timeout_ms=s->store.boot.timeout_ms;
}
int simulate_open(simulator *s, reply *out, const char *port) {
    static const char *names[]={"","empty","missing","collision","bcc","crc","silent","io","nak1","nak2","lost-ack"};
    if (strncmp(port,"sim://",6)) return 0;
    port+=6;
    for (unsigned i=0;i<64;i++) memset(s->memory[i],i,16);
    s->uid_size=4;
    static const struct { const char *name; uint8_t last, size; } profiles[]={
        {"ultralight",15,0},{"ul11",15,11},{"ul21",35,14},
        {"ntag213",39,15},{"ntag215",129,17},{"ntag216",225,19},
        {"ntag213-protected",39,15},{"ntag213-crc",39,15}
    };
    int blank=!strncmp(port,"blank-",6);
    int factory=!strncmp(port,"factory-",8);
    if (blank || factory) port+=blank ? 6 : 8;
    for (unsigned i=0;i<sizeof profiles/sizeof profiles[0];i++) {
        if (strcmp(port,profiles[i].name)) continue;
        s->last=profiles[i].last;
        s->storage=profiles[i].size;
        s->protected_tag=!strcmp(port,"ntag213-protected");
        s->bad_crc=!strcmp(port,"ntag213-crc");
        s->uid_size=7;
        uint8_t header[]={1,2,3,0x88,4,5,6,7,0,0x48,0,0};
        memcpy(s->pages,header,sizeof header);
        if (s->storage>=15) {
            s->pages[12]=0xe1; s->pages[13]=0x10;
            s->pages[14]=s->last==39 ? 0x12 : s->last==129 ? 0x3e : 0x6d;
        }
        for (unsigned j=16;j<sizeof s->pages;j++) s->pages[j]=(uint8_t)j;
        if (s->storage>=15) {
            static const uint8_t fixture[]={3,12,0xd1,1,8,'T',2,'e','n','H','e','l','l','o',0xfe};
            memset(s->pages+16,0,sizeof s->pages-16);
            memcpy(s->pages+16,fixture,sizeof fixture);
        }
        if (blank || factory) {
            memset(s->pages+16,0,sizeof s->pages-16);
            if (blank) memset(s->pages+12,0,4);
            else if (s->storage>=15) {
                static const uint8_t tlv[]={1,3,0xa0,12,52,3,0,254};
                memcpy(s->pages+16,tlv+(s->last==39 ? 0 : 5),s->last==39 ? 8 : 3);
            }
        }
        break;
    }
    if (!strcmp(port,"otk-classic")) {
        memset(s->memory[4],0,16);
        s->memory[7][6]=0xff;
        s->memory[7][7]=0x07;
        s->memory[7][8]=0x80;
    }
    else if (s->last) { /* Type 2 profile selected above. */ }
    else if (!strcmp(port,"uid7")) s->uid_size=7;
    else if (!strcmp(port,"uid10")) s->uid_size=10;
    else {
        while (s->fault<sizeof names/sizeof names[0] && strcmp(names[s->fault],port))
            ++s->fault;
        if (s->fault==sizeof names/sizeof names[0]) return 0;
    }
    memset(s->flash,255,sizeof s->flash);
    boot(s);
    out->config=&s->store;
    out->reader=&s->reader;
    return 1;
}

void simulate_run(simulator *s, reply *out) {
    if (s->store.restart) boot(s);
    for (unsigned i=0;i<500 && s->reader.phase;++i)
        reader_step(&s->reader,++out->now,out);
}
