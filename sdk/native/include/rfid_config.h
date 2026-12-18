#pragma once
#include <stdint.h>

// Fixed byte fields, no native integers or implicit padding on the wire.
typedef struct { uint8_t interval_10ms, insert_count, remove_count; } rfid_poll_v1;
typedef struct {
    char name[16];
    uint8_t gain, timeout_ms, spi_mhz, cpu_mhz, cs, reset, irq;
} rfid_config_v1;
typedef struct {
    char serial[20], model[16], revision[8], batch[12], date[11];
} rfid_identity_v1;
typedef struct {
    rfid_identity_v1 identity;
    char profile[16];
    uint8_t board_lo, board_hi;
    rfid_config_v1 defaults;
} rfid_factory_v1;
typedef struct {
    uint32_t generation;
    uint8_t schema, slot, valid_mask, flags;
} rfid_npart_v1;
enum { RFID_DIRTY=1, RFID_REBOOT_REQUIRED=2, RFID_NPART_READ_ONLY=4 };
enum { RFID_CONFIG_INVALID=0x701, RFID_STORAGE=0x702, RFID_FACTORY_LOCKED=0x703,
       RFID_INCOMPATIBLE=0x704 };
