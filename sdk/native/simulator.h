#pragma once
#include "drivers/mfrc522.h"
#include "wire.h"
#include "src/npart.h"
typedef struct {
    mfrc522 reader;
    np_store store;
    uint8_t flash[3*4096];
    int budget;
    uint8_t transfer[16], value_cmd, ready;
    uint8_t pages[226*4], last, storage, protected_tag, unlocked, bad_crc;
    uint8_t memory[64][16], pending_block;
    uint8_t regs[64], fifo[64], count, pos, uid_size, fault;
} simulator;
#ifdef __cplusplus
extern "C" {
#endif
int simulate_open(simulator *s, reply *out, const char *port);
void simulate_run(simulator *s, reply *out);
#ifdef __cplusplus
}
#endif
