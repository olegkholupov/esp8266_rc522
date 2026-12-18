#pragma once
#include "rfid_config.h"
#include "wire.h"
#ifdef __cplusplus
extern "C" {
#endif
#define NP_BASE 0x100000u
#define NP_RECORD 256
typedef struct {
    void *ctx;
    int (*read)(void *,unsigned,void *,unsigned);
    int (*erase)(void *,unsigned);
    int (*write)(void *,unsigned,void *,unsigned);
} np_io;
typedef struct {
    np_io io;
    rfid_poll_v1 poll,poll_saved;
    struct {
        uint32_t last,heartbeat;
        uint16_t serial,error;
        uint8_t enabled,busy,count,head,confirm,overflow;
        uint8_t ids[8][11],present[8],hits[8];
        uint8_t stable[11],candidate[11],queue[8][32];
    } watch;
    rfid_factory_v1 factory;
    rfid_config_v1 saved,current,boot;
    uint32_t generation;
    uint8_t active,mask,locked,restart,factory_sealed;
    uint32_t led_start;
    uint8_t led_mask,led_saved,led_on,led_event,led_fault;
    uint32_t scratch[NP_RECORD/4],verify[NP_RECORD/4];
} np_store;
void watch_tick(reply *,int idle);
void watch_dispatch(reply *,const uint8_t *);
void np_init(np_store *,np_io);
void np_dispatch(reply *,const uint8_t *);
#ifdef __cplusplus
}
#endif
