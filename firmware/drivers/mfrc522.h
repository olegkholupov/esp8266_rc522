#pragma once
#include "hal/reader.h"

typedef struct {
    reader_bus bus;
    uint32_t started;
    uint16_t seq, command;
    uint8_t phase, level, block[5], card[14], version;
    uint8_t selected, authenticated, sector;
    uint8_t transfer_ready, t2_last, t2_expected, t2_legacy;
    uint8_t write_frame[18];
    uint8_t gain,timeout_ms;
    int fault;
} mfrc522;

void type2_start(mfrc522 *, uint16_t, uint16_t, const uint8_t *, uint32_t, void *);
void classic_start(mfrc522 *r, uint16_t seq, uint16_t cmd, const uint8_t *args,
                   uint32_t now, void *output);
void reader_start(mfrc522 *r, uint16_t seq, uint16_t cmd, uint32_t now);
void reader_step(mfrc522 *r, uint32_t now, void *output);
