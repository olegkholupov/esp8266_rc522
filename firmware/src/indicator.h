#pragma once
#include "npart.h"
#include "drivers/mfrc522.h"

// Called once per completed response, before transmission starts.
static inline void led_response(np_store *s,const reply *out) {
    unsigned cmd=get16(out->bytes+6);
    if (cmd<READER_RESET || cmd>T2_LOCK) return;
    unsigned error=out->bytes[3]==ERROR_RESPONSE ? get16(out->bytes+10) : 0;
    if (error==0x101 || error==0x102) s->led_fault=1;
    else if (!error) s->led_fault=0;
    unsigned pulses=0;
    if (error) {
        if (error!=0x201 && error!=0x101 && error!=0x102) pulses=3; // Polling an empty field is normal.
    } else if (cmd==CARD_SCAN || cmd==CARD_IDENTIFY) pulses=1;
    else if (cmd==CLASSIC_WRITE || cmd==CLASSIC_TRANSFER ||
             cmd==T2_WRITE || cmd==T2_INIT_CC || (cmd>=T2_INCREMENT && cmd<=T2_LOCK)) pulses=2;
    if (pulses && (s->led_mask&(1u<<pulses))) {
        if (s->led_event>=pulses && out->now-s->led_start<240u*s->led_event) return;
        s->led_event=pulses;
        s->led_start=out->now;
    }
}

static inline int led_tick(np_store *s,const mfrc522 *r,uint32_t now) {
    uint32_t elapsed=now-s->led_start;
    if (elapsed>=240u*s->led_event) s->led_event=0;
    if ((s->led_fault || r->lab_failed) && (s->led_mask&32)) return now%200<100;
    if (r->lease && (s->led_mask&16)) return now%1000<500;
    if (s->led_event && (s->led_mask&(1u<<s->led_event))) return elapsed%240<110;
    return (s->led_mask&1) && now%3000<80;
}
