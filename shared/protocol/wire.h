#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

enum { PING = 1, DEVICE_INFO = 2, BOARD_INFO = 6, HARDWARE_CONFIG, CHIP_INFO, FLASH_INFO,
       READER_RESET=0x101, READER_VERSION=0x105, CARD_SCAN=0x201,
       CLASSIC_AUTH=0x301, CLASSIC_READ=0x302, CLASSIC_WRITE=0x303,
       CLASSIC_INCREMENT=0x304, CLASSIC_DECREMENT=0x305,
       CLASSIC_RESTORE=0x306, CLASSIC_TRANSFER=0x307,
       T2_INFO=0x401, T2_READ, T2_WRITE, T2_FAST, T2_AUTH, T2_COUNTER, T2_SIGNATURE, T2_INIT_CC,
       CFG_GET=0x600, CFG_STATUS, CFG_VALIDATE, CFG_APPLY, CFG_SAVE, CFG_RELOAD,
       CFG_RESET, CFG_REBOOT, FACTORY_GET, FACTORY_PROVISION,
       RESPONSE = 1, ERROR_RESPONSE = 3,
       MAX_DATA = 512, FRAME_SIZE = MAX_DATA + 12 };

static inline uint8_t type2_cc_size(unsigned last) {
    switch (last) {
    case 15: return 6;
    case 35: return 16;
    case 39: return 0x12;
    case 129: return 0x3e;
    case 225: return 0x6d;
    default: return 0;
    }
}

static inline int classic_data_block(uint8_t block) {
    return block!=0 && (block<128 ? block%4!=3 : block%16!=15);
}

typedef struct {
    uint8_t bytes[FRAME_SIZE];
    unsigned used;
    uint32_t last_ms;
} parser;

typedef void (*receiver)(void *, const uint8_t *);
uint16_t get16(const uint8_t *p);
unsigned encode(uint8_t *out, uint8_t flags, uint16_t seq, uint16_t cmd,
                const uint8_t *data, unsigned size);
void feed(parser *p, uint8_t byte, uint32_t ms, receiver receive, void *ctx);
void dispatch(void *ctx, const uint8_t *frame);
typedef struct {
    uint8_t bytes[FRAME_SIZE];
    unsigned size;
    uint8_t simulated;
    uint32_t chip_id, flash_id, now;
    void *reader,*config;
} reply;

#ifdef __cplusplus
}
#endif
