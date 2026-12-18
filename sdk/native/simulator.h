#pragma once
#include "drivers/mfrc522.h"
#include "wire.h"
#include "src/npart.h"
typedef struct {
    mfrc522 reader;
    np_store store;
    uint8_t flash[3*4096];
    int budget;
    uint32_t timer_us;
    uint8_t lab_version,lab_bad,lab_timeout;
    uint8_t transfer[16], value_cmd, ready;
    uint8_t config[16],dynamic[4],failures,counted;
    uint32_t counters[3];
    uint8_t pages[226*4], last, storage, protected_tag, unlocked, bad_crc;
    uint8_t memory[64][16], pending_block, key_profile;
    uint8_t halted, woke;
    uint8_t population,dominance,invalid_position,ids[9][11];
    unsigned active_mask,halt_mask;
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
