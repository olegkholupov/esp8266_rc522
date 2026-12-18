#include "simulator.h"
#include "src/indicator.h"
#include "boards/board_select.h"
#include <string.h>

enum { NONE, EMPTY, MISSING, COLLISION, BCC, CRC, SILENT, IO, NAK1, NAK2, LOST_ACK, HALT_REPLY, REQA_REPLY, NO_WAKE, SWAPPED };

static void reset(void *ctx, int asserted) {
    simulator *s=ctx;
    if (!asserted) return;
    s->active_mask=s->halt_mask=0;
    s->halted=s->woke=0;
    s->unlocked=s->counted=0;
    s->value_cmd=s->ready=0;
    s->pending_block=0;
    memset(s->regs,0,sizeof s->regs);
    s->regs[0x37]=s->fault==MISSING ? 0xff : s->lab_version;
    s->regs[0x26]=0x48;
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

static int page_locked(simulator *s,unsigned page) {
    if (page<16) return (s->pages[10+page/8]>>(page%8))&1;
    unsigned bit=(page-16)/(s->last>=129 ? 16 : 2);
    return (s->dynamic[bit/8]>>(bit%8))&1;
}

static void type2_reply(simulator *s, unsigned n) {
    uint8_t *b=s->fifo;
    unsigned first=b[1], end=b[0]==0x30 ? first+3 : b[2];
    unsigned len=0;
    int ack=0;
    unsigned cfg=t2_config_page(s->last), access=s->config[4], limit=access&7;
    int restricted=!s->unlocked && s->config[3]<=s->last;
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
        if (first>end || end>cfg+1 || end-first>=15) break;
        if (restricted && (access&128) && end>=s->config[3]) break;
        if (s->last>=39 && (access&16) && !s->counted) {
            if (s->counters[2]<0xffffff) ++s->counters[2];
            s->counted=1;
        }
        len=(end-first+1)*4;
        for (unsigned i=first;i<=end;i++) {
            const uint8_t *src=i<=s->last ? s->pages+4*i :
                               i<cfg ? s->dynamic : s->config+4*(i-cfg);
            memcpy(b+4*(i-first),src,4);
        }
        break;
    case 0xa2:
        if (restricted && first>=s->config[3]) break;
        if (n==8 && first==2) {
            s->pages[10]|=b[4]; s->pages[11]|=b[5]; ack=10;
        } else if (n==8 && s->last>15 && first==s->last+1u) {
            for (int i=0;i<3;i++) s->dynamic[i]|=b[2+i];
            ack=10;
        } else if (n==8 && first>=cfg && first<=cfg+3) {
            if ((access&64) && first<cfg+2) break;
            memcpy(s->config+4*(first-cfg),b+2,4);
            ack=10;
        } else if (n==8 && first==3 && !s->pages[12] && b[2]==0xe1 && b[3]==0x10 && !b[5]) {
            for (int j=0;j<4;j++) s->pages[12+j]|=b[2+j];
            ack=10;
        } else if (n==8 && first>=4 && first<=s->last && !page_locked(s,first)) {
            memcpy(s->pages+first*4,b+2,4);
            ack=10;
        }
        break;
    case 0x1b:
        if (n!=7 || !s->storage || (limit && s->failures>=limit)) break;
        if (!memcmp(b+1,s->config+8,4)) {
            s->unlocked=1; s->failures=0;
            memcpy(b,s->config+12,2); len=2;
        } else if (limit) ++s->failures;
        break;
    case 0x39:
        if (n==4 && s->storage && first<=2 && (s->storage<15 || first==2)) {
            if (s->last>=39 && (access&8) && !s->unlocked) break;
            unsigned value=s->counters[first];
            b[0]=value; b[1]=value>>8; b[2]=value>>16; len=3;
        }
        break;
    case 0x3e:
        if (n==4 && first<3 && s->storage && s->last<=35) { b[0]=0xbd; len=1; }
        break;
    case 0xa5:
        if (n==8 && first<3 && s->storage && s->last<=35) {
            unsigned delta=b[2]|(b[3]<<8)|(b[4]<<16);
            if (delta<=0xffffff-s->counters[first]) {
                s->counters[first]+=delta;
                ack=10;
            }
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

// A population responds to transmitted NVB and prefix bits, independently
// of the driver's choice of branch. Bits on the wire are LSB first.
static int population_reply(simulator *s,unsigned n) {
    uint8_t *b=s->fifo;
    if (n==1 && (b[0]==0x26 || b[0]==0x52)) {
        if (b[0]==0x52) s->halt_mask=0;
        s->active_mask=((1u<<s->population)-1)&~s->halt_mask;
        if (s->active_mask==3 && (s->dominance==1 ||
            (s->dominance==2 && (s->regs[0x26]&0x70)==0x30))) s->active_mask=2;
        if (!s->active_mask) {s->regs[4]=1;return 1;}
        int atqa=-1;
        for (int i=0;i<s->population;i++) if (s->active_mask&(1u<<i)) {
            int v=4+64*((s->ids[i][0]-4)/3);
            if (atqa>=0 && atqa!=v) {s->regs[4]=2;s->regs[6]=8;return 1;}
            atqa=v;
        }
        b[0]=atqa; b[1]=0; s->count=2;
        return 1;
    }
    if (n==4 && b[0]==0x50 && !sim_crc(b,4)) {
        s->halt_mask|=s->active_mask;
        s->regs[4]=1;
        return 1;
    }
    if (b[0]!=0x93 && b[0]!=0x95 && b[0]!=0x97) return 0;
    if (s->dominance==2 && s->active_mask==3) {s->regs[4]=1;return 1;}
    unsigned offset=3*((b[0]-0x93)/2);
    int select=b[1]==0x70;
    unsigned known=select ? 40 : 8*(b[1]>>4)+(b[1]&15)-16;
    if ((select && (n!=9 || sim_crc(b,n))) || (!select &&
        (known>=32 || n!=2+(known+7)/8 || (s->regs[13]&0x77)!=17*(known%8)))) return 1;
    unsigned matches=0,collision=40;
    uint8_t first[5]={0},sak=0;
    for (int i=0;i<s->population;i++) {
        if (!(s->active_mask&(1u<<i))) continue;
        uint8_t *id=s->ids[i];
        if (id[0]<offset+4) continue;
        int ct=id[0]>offset+4;
        uint8_t block[5]={0x88};
        memcpy(block+ct,id+1+offset,4-ct);
        block[4]=block[0]^block[1]^block[2]^block[3];
        unsigned k=0;
        while (k<known && !((block[k/8]^b[2+k/8])&(1u<<(k%8)))) ++k;
        if (k!=known) continue;
        if (!matches) {
            memcpy(first,block,5);
            sak=ct ? 4 : id[0]==4 ? 8 : 0;
        } else {
            while (k<collision && !((block[k/8]^first[k/8])&(1u<<(k%8)))) ++k;
            collision=k;
        }
        matches|=1u<<i;
    }
    if (!matches) {s->regs[4]=1;return 1;}
    if (select) {
        s->active_mask=matches;
        if (s->population==2 && s->ids[1][0]==7 && !(sak&4)) {
            s->last=sak ? 0 : 225;
            s->storage=sak ? 0 : 19;
            s->uid_size=sak ? 4 : 7;
        }
        b[0]=sak;
        unsigned crc=sim_crc(b,1);
        b[1]=crc; b[2]=crc>>8; s->count=3;
    } else {
        unsigned skip=known/8;
        s->count=5-skip;
        memcpy(b,first+skip,s->count);
        b[0]&=0xffu<<(known%8);
        if (collision<32) {
            s->regs[4]=2; s->regs[6]=8;
            s->regs[14]=s->invalid_position ? 32 : (collision+1)%32;
            for (unsigned k=collision;k<40;k++) b[k/8-skip]&=~(1u<<(k%8));
        }
    }
    return 1;
}

static void respond(simulator *s) {
    unsigned n=s->count;
    uint8_t *b=s->fifo;
    s->pos=s->count=0;
    if (s->fault==SILENT) return;
    s->regs[4]=0x20;
    s->regs[12]=0;
    s->regs[6]=0;
    if (s->population && population_reply(s,n)) return;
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
            ok=ok && b[1]>0 && b[1]<64 && (b[1]%4!=3 || (s->key_profile && b[0]==0xa0)) && s->fault!=NAK1;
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
    if (n==4 && b[0]==0x50 && !b[1] && !sim_crc(b,4)) {
        s->halted=1;
        s->regs[4]=s->fault==HALT_REPLY ? 0x20 : 1;
        s->count=0;
        return;
    }
    if (n==1 && (b[0]==0x52 || b[0]==0x26) && s->regs[13]==0x87) {
        if (s->halted) {
            if ((b[0]==0x26 && s->fault!=REQA_REPLY) || s->fault==NO_WAKE) {
                s->regs[4]=1;
                s->count=0;
                return;
            }
            s->halted=0;
            s->woke=1;
        }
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
            if (s->key_profile && block%4==3 && (i<6 || (i>=10 && s->key_profile==2))) b[i]=0;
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
        if (s->woke && s->fault==SWAPPED) b[3]^=1;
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

static void timer_step(simulator *s,unsigned us) {
    uint8_t *v=s->regs;
    if (!(v[7]&8)) return;
    unsigned pre=((v[42]&15)<<8)|v[43],reload=(v[44]<<8)|v[45];
    unsigned period=(unsigned)(((uint64_t)reload*(2*pre+1)*100+1355)/1356);
    if (!period) period=1;
    s->timer_us+=us;
    if (s->timer_us>=period) {
        v[4]|=1;
        if (v[42]&16) s->timer_us%=period;
        else { v[7]&=~8; v[46]=v[47]=0; return; }
    }
    unsigned remaining=reload-(unsigned)((uint64_t)reload*s->timer_us/period);
    v[46]=remaining>>8;
    v[47]=remaining;
}
static int irq_active(void *ctx) {
    uint8_t *v=((simulator*)ctx)->regs;
    return !!((v[2]&v[4]&127)|(v[3]&v[5]&20));
}

static int exchange(void *ctx, uint8_t address, uint8_t value, uint8_t *result) {
    simulator *s=ctx;
    if (s->fault==IO || (address&1)) return 0;
    unsigned reg=(address>>1)&63;
    if (address&128) {
        if (reg==9 && s->pos>=s->count) return 0;
        *result=reg==9 ? s->fifo[s->pos++] : reg==10 ? s->count-s->pos : s->regs[reg];
    } else if (reg==1 && value==15) reset(ctx,1);
    else if (reg==12 && (value&192)) {
        if (value&128) s->regs[7]&=~8;
        if (value&64) { s->regs[7]|=8; s->timer_us=0; timer_step(s,0); }
    }
    else if (reg==4 || reg==5) s->regs[reg]&=~value;
    else if (reg==10 && (value&128)) s->count=s->pos=0;
    else if (reg==9) {
        if (s->pos) {
            memmove(s->fifo,s->fifo+s->pos,s->count-s->pos);
            s->count-=s->pos;
            s->pos=0;
        }
        if (s->count>=64) return 0;
        s->fifo[s->count++]=value;
    } else {
        s->regs[reg]=value;
        if (reg==1 && value==1) s->count=s->pos=0;
        if (reg==1 && value==3 && !s->lab_timeout) {
            if (s->regs[0x36]==9) {
                static const uint8_t reference[64]={
                    0,235,102,186,87,191,35,149,208,227,13,61,39,137,92,222,
                    157,59,167,0,33,91,137,130,81,58,235,2,12,165,0,73,
                    124,132,77,179,204,210,27,129,93,72,118,213,113,97,33,169,
                    134,150,131,56,207,157,91,109,220,21,186,62,125,149,59,47};
                memcpy(s->fifo,reference,64);
                if (s->lab_bad) s->fifo[1]^=1;
                s->count=64; s->pos=0;
            } else {
                uint16_t crc=sim_crc(s->fifo+s->pos,s->count-s->pos);
                s->regs[0x22]=crc;
                s->regs[0x21]=crc>>8;
                s->regs[5]|=4;
            }
        }
        if (reg==1 && value==14) {
            int ok=s->count==12 && (s->fifo[0]==0x60 || s->fifo[0]==0x61);
            if (s->key_profile) {
                unsigned trailer=s->fifo[1]|3;
                int key_b=s->fifo[0]==0x61;
                ok=ok && trailer<64 && (!key_b || s->key_profile==2) &&
                   !memcmp(s->fifo+2,s->memory[trailer]+(key_b ? 10 : 0),6);
            } else for (int i=2;i<8;i++) ok &= s->fifo[i]==255;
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
    if (s->reader.bus.interrupt) s->reader.bus.irq_active=irq_active;
    s->reader.gain=s->store.boot.gain;
    s->reader.timeout_ms=s->store.boot.timeout_ms;
}
int simulate_open(simulator *s, reply *out, const char *port) {
    static const char *names[]={"","empty","missing","collision","bcc","crc","silent","io","nak1","nak2","lost-ack","halt-reply","reqa-reply","no-wake","swapped"};
    if (strncmp(port,"sim://",6)) return 0;
    port+=6;
    s->lab_version=0x92;
    if (!strcmp(port,"lab82")) {s->lab_version=0x82;port="";}
    if (!strcmp(port,"lab-timeout")) {s->lab_timeout=1;port="";}
    if (!strcmp(port,"lab-bad")) {s->lab_bad=1;port="";}
    for (unsigned i=0;i<64;i++) memset(s->memory[i],i,16);
    s->uid_size=4;
    s->config[3]=255;
    const uint8_t synthetic[]={1,2,3,4,0xab,0xcd};
    memcpy(s->config+8,synthetic,6);
    for (unsigned i=0;i<3;i++) s->counters[i]=0x123456;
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
        if (s->protected_tag) { s->config[3]=4; s->config[4]=128; }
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
    if (!strcmp(port,"multi-pair") || !strcmp(port,"dominant") || !strcmp(port,"dominant-retry")) {
        s->dominance=!strcmp(port,"dominant") ? 1 : !strcmp(port,"dominant-retry") ? 2 : 0;
        s->population=2;
        for (int i=0;i<2;++i) {
            s->ids[i][0]=4+i*3;
            for (int j=1;j<=s->ids[i][0];j++) s->ids[i][j]=j;
        }
        const uint8_t header[]={1,2,3,0x88,4,5,6,7,0,0x48,0,0,0xe1,0x10,0x6d,0};
        memcpy(s->pages,header,sizeof header);
    }
    else if (!strncmp(port,"bit-",4) && strlen(port)==6 &&
        port[4]>='0' && port[4]<='3' && port[5]>='0' && port[5]<='9') {
        unsigned bit=(port[4]-'0')*10+port[5]-'0';
        if (bit>=32) return 0;
        s->population=2;
        for (int i=0;i<2;++i) {
            s->ids[i][0]=4;
            for (int j=1;j<=4;++j) s->ids[i][j]=j;
        }
        s->ids[1][1+bit/8]^=1u<<(bit%8);
    }
    else if (!strcmp(port,"multi") || !strcmp(port,"multi-full") || !strcmp(port,"multi-invalid")) {
        s->population=!strcmp(port,"multi-full") ? 9 : 6;
        s->invalid_position=!strcmp(port,"multi-invalid");
        for (int i=0;i<s->population;i++) {
            s->ids[i][0]=i<2 || i>=6 ? 4 : i<4 ? 7 : 10;
            for (int j=1;j<=s->ids[i][0];j++) s->ids[i][j]=j;
        }
        s->ids[1][4]^=128; // CL1 bit 32, CollPos encoded as zero.
        s->ids[3][5]^=4;   // CL2 bit 11.
        s->ids[5][7]^=128; // CL3 bit 8.
        for (int i=6;i<s->population;i++) s->ids[i][2]=i;
    }
    else if (!strcmp(port,"classic-keys") || !strcmp(port,"classic-b") || !strcmp(port,"classic-corrupt")) {
        s->key_profile=!strcmp(port,"classic-b") ? 2 : 1;
        for (int i=3;i<64;i+=4) {
            uint8_t *trailer=s->memory[i];
            memset(trailer,255,16);
            trailer[6]=s->key_profile==2 ? 0x7f : 0xff;
            trailer[7]=7;
            trailer[8]=s->key_profile==2 ? 0x88 : 0x80;
            trailer[9]=0x69;
            if (!strcmp(port,"classic-corrupt")) trailer[6]^=1;
        }
    }
    else if (!strcmp(port,"otk-classic")) {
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
    // Advance the virtual clock between host requests, outside the response buffer.
    if (s->store.watch.enabled) {
        reply internal={0};
        internal.reader=&s->reader;
        internal.config=&s->store;
        internal.now=out->now+50;
        watch_tick(&internal,1);
        for (unsigned i=0;i<3000 && s->reader.phase;++i)
            reader_step(&s->reader,++internal.now,&internal);
        watch_tick(&internal,0);
        out->now=internal.now;
    }
    for (unsigned i=0;i<3000 && s->reader.phase;++i)
        reader_step(&s->reader,++out->now,out);
    if (out->size) led_response(&s->store,out);
    timer_step(s,1000);
    s->store.led_on=led_tick(&s->store,&s->reader,++out->now);
}
