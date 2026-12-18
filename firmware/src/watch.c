#include "npart.h"
#include "drivers/mfrc522.h"
#include <string.h>

#ifdef __XTENSA__
#define CODE __attribute__((section(".irom0.text")))
#else
#define CODE
#endif

static CODE void enqueue(np_store *s,uint32_t now,unsigned kind,unsigned error) {
    if (s->watch.count==8) {
        s->watch.head=(s->watch.head+1)%8;
        s->watch.count--;
        s->watch.overflow=1;
    }
    uint8_t *e=s->watch.queue[(s->watch.head+s->watch.count++)%8];
    e[0]=kind;
    e[1]=0;
    ++s->watch.serial;
    e[2]=s->watch.serial;
    e[3]=s->watch.serial>>8;
    for (unsigned i=0;i<4;i++) e[4+i]=now>>(8*i);
    e[8]=error;
    e[9]=error>>8;
    memcpy(e+10,s->watch.stable,11);
    memcpy(e+21,error ? s->watch.stable : s->watch.candidate,11);
}

static CODE void observe_field(np_store *s,reply *out) {
    const uint8_t *list=out->bytes+10;
    unsigned error=out->bytes[3]==ERROR_RESPONSE ? get16(list) : list[1] ? 0x802 : 0;
    memset(s->watch.stable,0,11);
    memset(s->watch.candidate,0,11);
    // Incomplete snapshots cannot prove absence.
    if (error) {
        memset(s->watch.hits,0,8);
        if (error!=s->watch.error) enqueue(s,out->now,6,error);
        s->watch.error=error;
        return;
    }
    s->watch.error=0;
    for (int i=0;i<8;i++) {
        uint8_t *id=s->watch.ids[i];
        if (!id[0]) continue;
        int found=0;
        for (int j=0;j<list[0];j++)
            if (!memcmp(id,list+5+j*12,11)) found=1;
        if (found) continue;
        if (s->watch.present[i]) {
            if (++s->watch.hits[i]<s->poll.remove_count) continue;
            memcpy(s->watch.stable,id,11);
            enqueue(s,out->now,2,0);
        }
        id[0]=s->watch.present[i]=s->watch.hits[i]=0;
    }
    memset(s->watch.stable,0,11);
    for (int j=0;j<list[0];j++) {
        const uint8_t *id=list+5+j*12;
        int index=-1;
        for (int i=0;i<8;i++) {
            if (!memcmp(id,s->watch.ids[i],11)) {index=i;break;}
            if (!s->watch.ids[i][0]) index=i;
        }
        if (index<0) continue; // Wait for a pending removal to free a slot.
        memcpy(s->watch.ids[index],id,11);
        if (s->watch.present[index]) {s->watch.hits[index]=0;continue;}
        if (++s->watch.hits[index]<s->poll.insert_count) continue;
        s->watch.hits[index]=0;
        s->watch.present[index]=1;
        memcpy(s->watch.candidate,id,11);
        enqueue(s,out->now,1,0);
        if (s->led_mask&2) {s->led_start=out->now;s->led_event=1;}
    }
}

static CODE void observe(np_store *s,reply *out) {
    unsigned code=out->bytes[3]==ERROR_RESPONSE ? get16(out->bytes+10) : 0;
    // Only a hardware-confirmed NO_CARD is evidence of removal.
    if (code && code!=0x201) {
        s->watch.confirm=0;
        if (code!=s->watch.error) enqueue(s,out->now,6,code);
        s->watch.error=code;
        return;
    }
    s->watch.error=0;
    uint8_t uid[11]={0};
    if (!code) memcpy(uid,out->bytes+13,11);
    if (!memcmp(uid,s->watch.stable,11)) {
        s->watch.confirm=0;
        return;
    }
    if (memcmp(uid,s->watch.candidate,11)) {
        memcpy(s->watch.candidate,uid,11);
        s->watch.confirm=0;
    }
    if (++s->watch.confirm<(uid[0] ? s->poll.insert_count : s->poll.remove_count)) return;
    enqueue(s,out->now,!uid[0] ? 2 : s->watch.stable[0] ? 3 : 1,0);
    memcpy(s->watch.stable,uid,11);
    s->watch.confirm=0;
    if (uid[0] && (s->led_mask&2)) {
        s->led_start=out->now;
        s->led_event=1;
    }
}

// Consume internal scans before the UART transmitter sees them.
CODE void watch_tick(reply *out,int idle) {
    np_store *s=out->config;
    mfrc522 *r=out->reader;
    if (!s || !r || !s->watch.enabled || r->phase) return;
    if (s->watch.busy) {
        if (s->watch.enabled==2) observe_field(s,out);
        else observe(s,out);
        s->watch.busy=0;
        r->selected=0;
        out->size=0;
    }
    if (out->now-s->watch.heartbeat>=10000) s->watch.enabled=0;
    if (s->watch.enabled && idle && !out->size && !r->lease && !r->lab_failed &&
        out->now-s->watch.last>=10u*s->poll.interval_10ms) {
        s->watch.last=out->now;
        s->watch.busy=1;
        reader_start(r,0,s->watch.enabled==2 ? CARD_LIST : CARD_SCAN,out->now);
    }
}

CODE void watch_dispatch(reply *out,const uint8_t *f) {
    np_store *s=out->config;
    unsigned cmd=get16(f+6),seq=get16(f+4);
    uint8_t data[32]={0};
    unsigned size=0;
    if (!s || !out->reader || ((mfrc522 *)out->reader)->lab_failed || get16(f+8) || (cmd==WATCH_NEXT && !s->watch.enabled)) {
        data[0]=1; data[1]=8;
        out->size=encode(out->bytes,ERROR_RESPONSE,seq,cmd,data,2);
        return;
    }
    if (cmd==WATCH_BEGIN || cmd==WATCH_MULTI) {
        memset(&s->watch,0,sizeof s->watch);
        s->watch.enabled=cmd==WATCH_MULTI ? 2 : 1;
        s->watch.last=out->now-2000;
        mfrc522 *r=out->reader;
        r->selected=r->authenticated=r->transfer_ready=r->t2_last=0;
    } else if (cmd==WATCH_END) s->watch.enabled=0;
    else {
        size=32;
        if (s->watch.count) {
            memcpy(data,s->watch.queue[s->watch.head],32);
            data[1]=s->watch.overflow;
            s->watch.overflow=0;
            s->watch.head=(s->watch.head+1)%8;
            s->watch.count--;
        }
    }
    s->watch.heartbeat=out->now;
    out->size=encode(out->bytes,RESPONSE,seq,cmd,data,size);
}
