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
    rfid_factory_v1 factory;
    rfid_config_v1 saved,current,boot;
    uint32_t generation;
    uint8_t active,mask,locked,restart,factory_sealed;
    uint32_t scratch[NP_RECORD/4],verify[NP_RECORD/4];
} np_store;
void np_init(np_store *,np_io);
void np_dispatch(reply *,const uint8_t *);
#ifdef __cplusplus
}
#endif
