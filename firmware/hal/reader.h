#pragma once
#include <stdint.h>

// Full duplex, one CS pulse per two-byte register access.
typedef struct {
    void *context;
    int (*exchange)(void *, uint8_t address, uint8_t value, uint8_t *input);
    void (*reset)(void *, int asserted);
    int (*interrupt)(void *);
    uint32_t (*micros)(void);
    void (*speed)(unsigned mhz);
    int (*irq_active)(void *);
} reader_bus;
