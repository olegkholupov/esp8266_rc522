#pragma once
#include "hal/reader.h"

typedef struct {
    reader_bus bus;
    uint32_t started;
    uint16_t seq, command;
    uint8_t phase, level, block[5], card[14], version;
    uint8_t selected, authenticated, sector, auth_mask, trailer;
    uint8_t transfer_ready, t2_last, t2_expected, t2_legacy, t2_verified, policy[3];
    uint8_t known,target[11];
    uint8_t inv_trace[116];
    uint8_t iso[116], iso_first[14], iso_step;
    uint8_t write_frame[18];
    uint8_t gain,timeout_ms;
    uint32_t lease,last_lab;
    uint8_t lab_failed,lab_step,signature[64];
    unsigned lab_error;
    int fault;
    uint32_t trace_start,trace_dropped;
    uint8_t tracing,trace_count,trace[60][6];
} mfrc522;

uint8_t read_reg(mfrc522 *,unsigned);
void write_reg(mfrc522 *,unsigned,uint8_t);
void type2_start(mfrc522 *, uint16_t, uint16_t, const uint8_t *, uint32_t, void *);
void classic_start(mfrc522 *r, uint16_t seq, uint16_t cmd, const uint8_t *args,
                   uint32_t now, void *output);
void reader_start(mfrc522 *r, uint16_t seq, uint16_t cmd, uint32_t now);
void reader_step(mfrc522 *r, uint32_t now, void *output);
