#pragma once
#include <stdint.h>
#include "rfid_config.h"
#ifdef _WIN32
#ifdef RFID_BUILD
#define RFID_API __declspec(dllexport)
#else
#define RFID_API __declspec(dllimport)
#endif
#else
#define RFID_API __attribute__((visibility("default")))
#endif
#ifdef __cplusplus
extern "C" {
#endif
typedef struct rfid_reader *rfid_handle;
typedef struct {
    uint8_t protocol, simulated, major, minor, patch;
} rfid_info_v1;
#define RFID_PIN_UNUSED 255
typedef struct { uint16_t id; char name[16]; } rfid_board_v1;
RFID_API int32_t rfid_factory_provision_v1(rfid_handle h,uint32_t chip,const rfid_identity_v1 *value);
RFID_API int32_t rfid_sim_cut_after(rfid_handle h,int32_t bytes);
RFID_API int32_t rfid_sim_corrupt_slot(rfid_handle h,uint8_t slot);
RFID_API int32_t rfid_config_get_v1(rfid_handle h,rfid_config_v1 *v);
RFID_API int32_t rfid_config_validate_v1(rfid_handle h,const rfid_config_v1 *v);
RFID_API int32_t rfid_config_apply_v1(rfid_handle h,const rfid_config_v1 *v);
RFID_API int32_t rfid_factory_get_v1(rfid_handle h,rfid_factory_v1 *v);
RFID_API int32_t rfid_config_status_v1(rfid_handle h,rfid_npart_v1 *v);
RFID_API int32_t rfid_config_save(rfid_handle h);
RFID_API int32_t rfid_config_reload(rfid_handle h);
RFID_API int32_t rfid_config_reset(rfid_handle h);
RFID_API int32_t rfid_reboot(rfid_handle h);
RFID_API int32_t rfid_get_board_v1(rfid_handle handle, rfid_board_v1 *value);
typedef struct { uint8_t cs, reset, irq, sck, miso, mosi, led, buzzer, button; } rfid_hardware_v1;
RFID_API int32_t rfid_get_hardware_v1(rfid_handle handle, rfid_hardware_v1 *value);
typedef struct { uint32_t id; } rfid_chip_v1;
RFID_API int32_t rfid_get_chip_v1(rfid_handle handle, rfid_chip_v1 *value);
typedef struct { uint32_t id; uint8_t megabytes, map; } rfid_flash_v1;
RFID_API int32_t rfid_get_flash_v1(rfid_handle handle, rfid_flash_v1 *value);
enum { RFID_OK, RFID_INVALID, RFID_IO, RFID_TIMEOUT, RFID_PROTOCOL, RFID_DEVICE };
enum { RFID_READER_MISSING=0x101, RFID_BUS_ERROR=0x102, RFID_NO_CARD=0x201,
       RFID_COLLISION=0x203, RFID_CARD_TIMEOUT=0x204, RFID_BAD_FRAME=0x205 };
typedef struct { uint8_t atqa[2], sak, length, uid[10]; } rfid_card_v1;
enum { RFID_KEY_A=0x60, RFID_KEY_B=0x61, RFID_AUTH_FAILED=0x301,
       RFID_DENIED=0x302, RFID_NEED_AUTH=0x304, RFID_WRONG_CARD=0x305,
       RFID_PARTIAL=0x306, RFID_UNREAD=0xffff };
typedef struct {
    rfid_card_v1 card;
    uint16_t count;
    uint16_t status[256];
    uint8_t data[256][16];
} rfid_dump_v1;
RFID_API int32_t rfid_classic_auth(rfid_handle h, uint8_t block, uint8_t type, const uint8_t key[6]);
RFID_API int32_t rfid_classic_increment(rfid_handle h, uint8_t block, int32_t amount);
RFID_API int32_t rfid_classic_decrement(rfid_handle h, uint8_t block, int32_t amount);
RFID_API int32_t rfid_classic_restore(rfid_handle h, uint8_t block);
RFID_API int32_t rfid_classic_transfer(rfid_handle h, uint8_t block);
// Single attempt. On timeout, reselect and read before deciding on further action.
RFID_API int32_t rfid_classic_write(rfid_handle h, uint8_t block, const uint8_t data[16]);
RFID_API int32_t rfid_classic_read(rfid_handle h, uint8_t block, uint8_t data[16]);
RFID_API int32_t rfid_classic_dump_v1(rfid_handle h, uint8_t type, const uint8_t key[6], rfid_dump_v1 *dump);
// Reset returns the raw VersionReg byte after antenna initialization.
RFID_API int32_t rfid_reset(rfid_handle handle, uint8_t *version);
RFID_API int32_t rfid_scan_v1(rfid_handle handle, rfid_card_v1 *card);
// Scan first. legacy=1 explicitly selects the original Ultralight profile.
typedef struct { uint8_t version[8], last_page; } rfid_type2_info_v1;
RFID_API int32_t rfid_type2_info(rfid_handle h, uint8_t legacy, rfid_type2_info_v1 *info);
// Reads count consecutive pages; capacity is in bytes. Zero fast selects READ.
RFID_API int32_t rfid_type2_read(rfid_handle h, uint8_t first, uint8_t count, uint8_t fast,
                                 uint8_t *data, uint32_t capacity);
RFID_API int32_t rfid_type2_write(rfid_handle h, uint8_t page, const uint8_t data[4]);
RFID_API int32_t rfid_type2_auth(rfid_handle h, const uint8_t password[4], uint8_t pack[2]);
RFID_API int32_t rfid_type2_counter(rfid_handle h, uint8_t index, uint32_t *value);
RFID_API int32_t rfid_type2_signature(rfid_handle h, uint8_t signature[32]);
enum { RFID_NDEF_ABSENT=0x601, RFID_NDEF_MALFORMED=0x602, RFID_NDEF_UNSUPPORTED=0x603 };
enum { RFID_NDEF_RAW=0, RFID_NDEF_TEXT=1, RFID_NDEF_URI=2, RFID_NDEF_MAX=888 };
typedef struct {
    uint16_t count, type_offset, type_len, id_offset, id_len, payload_offset, payload_len, text_len;
    uint8_t tnf, kind;
    char language[64];
    uint8_t text[1332]; // UTF-8 bytes, length-delimited; may contain embedded NUL.
} rfid_ndef_record_v1;
// After Scan and Type2Info. Offsets in decoded records refer to the raw NDEF message.
RFID_API int32_t rfid_ndef_read_v1(rfid_handle h, uint8_t *dst, uint32_t capacity, uint16_t *length);
RFID_API int32_t rfid_ndef_decode_v1(const uint8_t *msg, uint32_t size, uint16_t index,
                                     rfid_ndef_record_v1 *out);
enum { RFID_NDEF_SPACE=0x604, RFID_NDEF_VERIFY=0x605 };
enum { RFID_NDEF_NOT_EMPTY=0x606, RFID_NDEF_CC_REQUIRED=0x607 };
// Explicit opt-in is required before programming a blank OTP/CC page.
RFID_API int32_t rfid_ndef_format_v1(rfid_handle h, uint8_t allow_init_cc);
// Write an encoded message or a single UTF-8 Text/URI record. No automatic retries.
RFID_API int32_t rfid_ndef_write_v1(rfid_handle h, const uint8_t *msg, uint32_t size);
RFID_API int32_t rfid_ndef_write_text_v1(rfid_handle h, const char *language,
                                         const uint8_t *text, uint32_t size);
RFID_API int32_t rfid_ndef_write_uri_v1(rfid_handle h, const char *uri);
// One caller per handle. The caller closes each successful open exactly once.
RFID_API int32_t rfid_open(const char *port, rfid_handle *out);
RFID_API void rfid_close(rfid_handle handle);
RFID_API int32_t rfid_ping(rfid_handle handle);
RFID_API int32_t rfid_get_info_v1(rfid_handle handle, rfid_info_v1 *info);
#ifdef __cplusplus
}
#endif
