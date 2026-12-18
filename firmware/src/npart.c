#include "npart.h"
#include "boards/board_select.h"
#include "drivers/mfrc522.h"
#include <string.h>

#ifdef __XTENSA__
#define NP_CODE __attribute__((section(".irom0.text")))
#else
#define NP_CODE
#endif

enum { HEADER=24, COMMIT=0x31544d43, MAGIC=0x3154504e };
static NP_CODE uint32_t get32(const uint8_t *p) {
    return get16(p)|((uint32_t)get16(p+2)<<16);
}
static NP_CODE void put(uint8_t *p,uint32_t v) {
    for (unsigned i=0;i<4;i++) p[i]=(uint8_t)(v>>(8*i));
}
static NP_CODE uint32_t checksum(const uint8_t *p,unsigned n) {
    uint32_t c=~0u;
    for (unsigned i=0;i<n;i++) {
        if (i>=16 && i<HEADER) continue;
        c^=p[i];
        for (int j=0;j<8;j++) c=(c>>1)^((0u-(c&1))&0xedb88320u);
    }
    return ~c;
}
static NP_CODE int text_ok(const char *p,unsigned n) {
    if (!p[0] || p[n-1]) return 0;
    unsigned i=0;
    for (;i<n && p[i];i++) if (p[i]<32 || p[i]>126) return 0;
    for (;i<n;i++) if (p[i]) return 0;
    return 1;
}
#define TEXT_OK(f) text_ok(f,sizeof(f))
static NP_CODE int passport(const rfid_identity_v1 *v) {
    if (!TEXT_OK(v->serial)||!TEXT_OK(v->model)||!TEXT_OK(v->revision)||
        !TEXT_OK(v->batch)||!TEXT_OK(v->date)) return 0;
    const char *d=v->date;
    for (int i=0;i<10;i++)
        if ((i==4 || i==7) ? d[i]!='-' : d[i]<'0' || d[i]>'9') return 0;
    int m=(d[5]-48)*10+d[6]-48,day=(d[8]-48)*10+d[9]-48;
    int year=(d[0]-48)*1000+(d[1]-48)*100+(d[2]-48)*10+d[3]-48;
    int leap=year%4==0 && (year%100!=0 || year%400==0);
    int last=m==2 ? 28+leap : m==4||m==6||m==9||m==11 ? 30 : 31;
    return year>=2000 && m>=1 && m<=12 && day>=1 && day<=last;
}
static NP_CODE int valid(const rfid_config_v1 *v) {
    unsigned used=BSP_BIT(STATUS_LED_PIN)|BSP_BIT(BUZZER_PIN)|BSP_BIT(BUTTON_PIN);
    uint8_t pins[]={v->cs,v->reset,v->irq};
    for (int i=0;i<3;i++) {
        unsigned p=pins[i];
        if (i && p==255) continue;
        if (!BSP_FREE(p) || (i==2 && p==16) || (used&(1u<<p))) return 0;
        used|=1u<<p;
    }
    return TEXT_OK(v->name) && (v->gain<=7 || v->gain==255) &&
        v->timeout_ms>=25 && v->timeout_ms<=100 &&
        (v->spi_mhz==1 || v->spi_mhz==2 || v->spi_mhz==4) &&
        (v->cpu_mhz==80 || v->cpu_mhz==160);
}
static NP_CODE int same(const void *a,const void *b,unsigned n) {return !memcmp(a,b,n);}
static NP_CODE int read_slot(np_store *s,unsigned slot,void *buf) {
    return s->io.read(s->io.ctx,slot*4096,buf,NP_RECORD);
}
// Fields 1..8 contain the config. Key 9 carries the factory identity and board.
static NP_CODE int parse(np_store *s,unsigned slot,rfid_factory_v1 *v) {
    uint8_t *p=(uint8_t *)s->scratch;
    if (!read_slot(s,slot,p)) {s->locked=1;return 0;}
    if (get32(p)!=MAGIC) {
        // Interrupted programming can leave a prefix of the magic word.
        // Erased bits are ones. Never reclaim unrelated data.
        if ((get32(p)&MAGIC)!=MAGIC) s->locked=1;
        for (unsigned i=4;i<NP_RECORD;i++) if (p[i]!=255) s->locked=1;
        return 0;
    }
    if (get32(p+20)!=COMMIT) return 0;
    if (!slot) s->factory_sealed=1;
    if (get16(p+4)!=1 || get16(p+6)!=HEADER || get32(p+12)>NP_RECORD-HEADER) {
        s->locked=1;
        return 0;
    }
    unsigned end=HEADER+get32(p+12),seen=0;
    if (get32(p+16)!=checksum(p,end)) return 0;
    for (unsigned i=HEADER;i<end;) {
        if (end-i<5) return 0;
        unsigned key=get16(p+i),type=p[i+2],len=get16(p+i+3);
        i+=5;
        if (len>end-i) return 0;
        if (key && key<=9) {
            unsigned width=key==1 ? 16 : key==9 ? sizeof(*v)-sizeof(v->defaults) : 1;
            if ((seen&(1u<<key)) || width!=len || type!=(len==1 ? 1u : 2u)) return 0;
            seen|=1u<<key;
            uint8_t *field=key==9 ? (uint8_t *)v : (uint8_t *)&v->defaults+(key==1 ? 0 : key+14);
            memcpy(field,p+i,len);
        }
        i+=len;
    }
    if (seen!=(slot ? 0x1fe : 0x3fe) || !valid(&v->defaults)) return 0;
    return slot || (passport(&v->identity) && TEXT_OK(v->profile) &&
        (v->board_lo+256*v->board_hi)==BOARD_ID);
}
NP_CODE void np_init(np_store *s,np_io io) {
    memset(s,0,sizeof(*s));
    s->io=io;
    rfid_factory_v1 v={0};
    if (parse(s,0,&v)) {
        s->mask=1;
        s->factory=v;
    } else {
        const rfid_factory_v1 bsp={.profile=BSP_STRING(BSP_CONFIG),
            .board_lo=BOARD_ID&255,.board_hi=BOARD_ID>>8,
            .defaults={"ESP-RC",255,40,1,80,RFID_PIN_CS,RFID_PIN_RST,RFID_PIN_IRQ}};
        s->factory=bsp;
    }
    s->saved=s->factory.defaults;
    for (unsigned slot=1;slot<=2;slot++) {
        if (!parse(s,slot,&v)) continue;
        s->mask|=1u<<slot;
        uint32_t gen=get32((uint8_t *)s->scratch+8);
        if (!s->active || (int32_t)(gen-s->generation)>0) {
            s->generation=gen;
            s->active=slot;
            s->saved=v.defaults;
        }
    }
    s->boot=s->current=s->saved;
}
static NP_CODE int persist(np_store *s,const rfid_identity_v1 *id) {
    if (s->locked) return RFID_INCOMPATIBLE;
    if (id && s->factory_sealed) return RFID_FACTORY_LOCKED;
    if (!id && s->active && same(&s->saved,&s->current,sizeof(s->saved))) return 0;
    unsigned slot=id ? 0 : s->active==1 ? 2 : 1;
    unsigned base=slot*4096;
    uint8_t *p=(uint8_t *)s->scratch;
    rfid_factory_v1 v=s->factory;
    unsigned end=HEADER;
    if (id) v.identity=*id;
    else v.defaults=s->current;
    if (!id && s->active) {
        // Preserve unrecognized TLVs of a compatible schema in place.
        rfid_factory_v1 old;
        if (!parse(s,s->active,&old) || get32(p+8)!=s->generation) return RFID_STORAGE;
        end+=get32(p+12);
        for (unsigned i=HEADER;i<end;i+=5+get16(p+i+3)) {
            unsigned k=get16(p+i);
            if (k && k<=8) memcpy(p+i+5,(uint8_t *)&v.defaults+(k==1 ? 0 : k+14),get16(p+i+3));
        }
    } else {
        memset(p,255,NP_RECORD);
        for (unsigned k=1;k<=(id ? 9u : 8u);k++) {
            unsigned len=k==1 ? 16 : k==9 ? sizeof(v)-sizeof(v.defaults) : 1;
            put(p+end,k);
            p[end+2]=len==1 ? 1 : 2;
            p[end+3]=len;
            p[end+4]=0;
            memcpy(p+end+5,k==9 ? (uint8_t *)&v : (uint8_t *)&v.defaults+(k==1 ? 0 : k+14),len);
            end+=5+len;
        }
    }
    put(p,MAGIC);
    put(p+4,1u|(HEADER<<16));
    put(p+8,id ? 1 : s->generation+1);
    put(p+12,end-HEADER);
    put(p+16,checksum(p,end));
    put(p+20,~0u);
    np_io *io=&s->io;
    // Schema 1 owns only the first 256 bytes. Do not erase foreign tails.
    for (unsigned i=NP_RECORD;i<4096;i+=NP_RECORD) {
        if (!io->read(io->ctx,base+i,s->verify,NP_RECORD)) return RFID_STORAGE;
        for (unsigned j=0;j<NP_RECORD/4;j++)
            if (s->verify[j]!=~0u) {s->locked=1; return RFID_INCOMPATIBLE;}
    }
    s->mask&=~(1u<<slot);
    if (!io->erase(io->ctx,slot) || !io->write(io->ctx,base,p,NP_RECORD) ||
        !read_slot(s,slot,s->verify) || !same(p,s->verify,NP_RECORD)) return RFID_STORAGE;
    // The marker is the only write that makes this generation selectable.
    put(p+20,COMMIT);
    if (!io->write(io->ctx,base+20,p+20,4) || !read_slot(s,slot,s->verify) ||
        !same(p,s->verify,NP_RECORD)) {
        s->locked=1; // Commit outcome uncertain until a fresh boot.
        return RFID_STORAGE;
    }
    s->mask|=1u<<slot;
    if (id) {s->factory=v; s->factory_sealed=1;}
    else {
        s->active=slot;
        s->generation++;
        s->saved=s->current;
    }
    return 0;
}
NP_CODE void np_dispatch(reply *out,const uint8_t *f) {
    np_store *s=out->config;
    uint16_t cmd=get16(f+6),n=get16(f+8);
    uint8_t buf[8]={0};
    const void *data=buf;
    unsigned len=0,error=0;
    unsigned required=cmd==CFG_VALIDATE || cmd==CFG_APPLY ? sizeof(s->current) :
        cmd==FACTORY_PROVISION ? sizeof(rfid_identity_v1)+4 : 0;
    if (!s || n!=required) error=RFID_CONFIG_INVALID;
    else switch(cmd) {
    case CFG_GET: data=&s->current; len=sizeof(s->current); break;
    case FACTORY_GET: data=&s->factory; len=sizeof(s->factory); break;
    case FACTORY_PROVISION:
        if (get32(f+10)!=out->chip_id || !passport((const rfid_identity_v1 *)(f+14))) error=RFID_CONFIG_INVALID;
        else error=persist(s,(const rfid_identity_v1 *)(f+14));
        break;
    case CFG_STATUS:
        put(buf,s->generation);
        buf[4]=1; buf[5]=s->active; buf[6]=s->mask;
        buf[7]=(!same(&s->current,&s->saved,sizeof(s->saved)) ? RFID_DIRTY : 0) |
            (!same(&s->current.spi_mhz,&s->boot.spi_mhz,5) ? RFID_REBOOT_REQUIRED : 0) |
            (s->locked ? RFID_NPART_READ_ONLY : 0);
        len=8;
        break;
    case CFG_VALIDATE: case CFG_APPLY:
        if (!valid((const rfid_config_v1 *)(f+10))) error=RFID_CONFIG_INVALID;
        else if (cmd==CFG_APPLY) memcpy(&s->current,f+10,n);
        break;
    case CFG_SAVE: error=persist(s,0); break;
    case CFG_RELOAD: s->current=s->saved; break;
    case CFG_RESET: s->current=s->factory.defaults; break;
    case CFG_REBOOT: s->restart=1; break;
    default: error=RFID_CONFIG_INVALID;
    }
    if (!error && out->reader) {
        mfrc522 *r=out->reader;
        r->gain=s->current.gain;
        r->timeout_ms=s->current.timeout_ms;
    }
    if (error) {put(buf,error);len=2;data=buf;}
    out->size=encode(out->bytes,error ? ERROR_RESPONSE : RESPONSE,get16(f+4),cmd,data,len);
}
