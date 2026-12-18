#pragma once
#include <stdint.h>
enum { RFID_LAB_BUSY=0x801, RFID_LAB_SESSION=0x802, RFID_LAB_DENIED=0x803,
       RFID_LAB_FIFO=0x804, RFID_LAB_TIMEOUT=0x805, RFID_LAB_VERIFY=0x806 };
enum { RFID_TEST_UNKNOWN, RFID_TEST_PASS, RFID_TEST_FAIL, RFID_TEST_UNSTABLE };
typedef struct { uint8_t version,verdict,signature[64]; } rfid_selftest_v1;
typedef struct { uint32_t samples,errors,min_us,max_us,total_us; } rfid_spi_v1;

enum { RFID_LAB_STATUS, RFID_LAB_RF, RFID_LAB_START, RFID_LAB_REPEAT,
       RFID_LAB_STOP, RFID_LAB_ENABLE, RFID_LAB_CLEAR };
typedef struct {
    uint8_t tx,mode,prescaler,reload_h,reload_l,count_h,count_l,
            com_enable,div_enable,com_irq,div_irq,status,irq_active;
} rfid_control_v1;
enum { RFID_TRACE_MAX=60, RFID_TRACE_READ=128, RFID_TRACE_FAULT=64 };
// Time in microseconds since capture began. Register 09, 21 and 22 values are suppressed.
typedef struct { uint32_t us; uint8_t address,value,reserved[2]; } rfid_access_v1;
typedef struct { uint32_t count,dropped; rfid_access_v1 entries[RFID_TRACE_MAX]; } rfid_trace_v1;

// Logical addresses, not SPI address bytes. Only ordinary writable fields.
static inline uint8_t rfid_lab_mask(uint8_t reg) {
    switch (reg) {
    case 0x0b: return 0x3f;
    case 0x0d: return 0x77;
    case 0x11: return 0x03;
    case 0x14: return 0x03;
    case 0x15: return 0x40;
    case 0x18: return 0xf7;
    case 0x26: return 0x70;
    case 0x2a: return 0x0f;
    case 0x2b: case 0x2c: case 0x2d: return 0xff;
    default: return 0;
    }
}
static inline int rfid_lab_readable(unsigned reg) {
    return (reg>=1 && reg<=14 && reg!=9) || (reg>=0x11 && reg<=0x19) ||
        (reg>=0x1c && reg<=0x1d) || reg==0x1f || reg==0x21 || reg==0x22 || reg==0x24 ||
        (reg>=0x26 && reg<=0x2f) || (reg>=0x31 && reg<=0x3b);
}
