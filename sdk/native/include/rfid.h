#pragma once
#include <stdint.h>
#include "rfid_config.h"
#include "rfid_lab.h"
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
RFID_API int32_t rfid_diag_begin(rfid_handle h);
RFID_API int32_t rfid_diag_end(rfid_handle h);
RFID_API int32_t rfid_diag_control(rfid_handle h,uint8_t op,uint16_t a,uint16_t b,rfid_control_v1 *out);
RFID_API int32_t rfid_diag_trace_start(rfid_handle h);
RFID_API int32_t rfid_diag_trace_stop(rfid_handle h,rfid_trace_v1 *out);
RFID_API int32_t rfid_diag_keep(rfid_handle h);
RFID_API int32_t rfid_diag_snapshot(rfid_handle h,uint8_t out[64]);
RFID_API int32_t rfid_diag_read(rfid_handle h,uint8_t reg,uint8_t *out);
RFID_API int32_t rfid_diag_modify(rfid_handle h,uint8_t reg,uint8_t mask,uint8_t bits,uint8_t *out);
RFID_API int32_t rfid_diag_fifo_write(rfid_handle h,const uint8_t *p,uint32_t count);
RFID_API int32_t rfid_diag_fifo_read(rfid_handle h,uint8_t *p,uint32_t count);
RFID_API int32_t rfid_diag_flush(rfid_handle h);
RFID_API int32_t rfid_diag_crc(rfid_handle h,const uint8_t *p,uint32_t count,uint16_t *out);
RFID_API int32_t rfid_diag_selftest(rfid_handle h,rfid_selftest_v1 *out);
RFID_API int32_t rfid_diag_spi(rfid_handle h,uint8_t mhz,uint32_t samples,rfid_spi_v1 *out);
RFID_API int32_t rfid_factory_provision_v1(rfid_handle h,uint32_t chip,const rfid_identity_v1 *value);
// OTK simulator only. 0 removes the tag, 1 selects Classic, 2 selects NTAG216.
RFID_API int32_t rfid_sim_tag(rfid_handle h,uint8_t kind);
RFID_API int32_t rfid_sim_cut_after(rfid_handle h,int32_t bytes);
RFID_API int32_t rfid_sim_corrupt_slot(rfid_handle h,uint8_t slot);
enum { RFID_LED_READY=1, RFID_LED_CARD=2, RFID_LED_WRITE=4, RFID_LED_ERROR=8,
       RFID_LED_LAB=16, RFID_LED_FAULT=32, RFID_LED_ALL=63 };
RFID_API int32_t rfid_led_get(rfid_handle h,uint8_t *mask,uint8_t *on);
enum { RFID_EVENT_NONE, RFID_CARD_INSERTED, RFID_CARD_REMOVED, RFID_CARD_CHANGED,
       RFID_READER_CONNECTED, RFID_READER_DISCONNECTED, RFID_READER_ERROR };
enum { RFID_WATCH_INACTIVE=0x801, RFID_FIELD_OVERFLOW=0x802 };
typedef struct {
    uint8_t kind, overflow;
    uint16_t sequence;
    uint32_t uptime_ms;
    uint16_t error;
    uint8_t previous_length, previous[10], length, uid[10];
} rfid_event_v1;
RFID_API int32_t rfid_poll_get_v1(rfid_handle h,rfid_poll_v1 *poll);
RFID_API int32_t rfid_poll_apply_v1(rfid_handle h,const rfid_poll_v1 *poll);
RFID_API int32_t rfid_config_apply_all_v1(rfid_handle h,const rfid_config_v1 *v,uint8_t mask,const rfid_poll_v1 *poll);
RFID_API int32_t rfid_watch_multi(rfid_handle h);
RFID_API int32_t rfid_watch_begin(rfid_handle h);
RFID_API int32_t rfid_watch_end(rfid_handle h);
// One owner per handle. A wait with no transition returns RFID_EVENT_NONE.
RFID_API int32_t rfid_wait_event_v1(rfid_handle h,uint32_t wait_ms,rfid_event_v1 *event);
RFID_API int32_t rfid_config_apply_led_v1(rfid_handle h,const rfid_config_v1 *v,uint8_t mask);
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
       RFID_PARTIAL=0x306, RFID_BAD_ACCESS=0x307, RFID_UNREAD=0xffff };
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
enum { RFID_ACCESS_NONE=0, RFID_ACCESS_A=1, RFID_ACCESS_B=2, RFID_ACCESS_AB=3 };
typedef struct {
    uint8_t raw[4], codes[4], sector, trailer, group;
    // Effective key masks. Data permissions are zero for the trailer itself.
    uint8_t read,write,increment,decrement;
    uint8_t write_key_a,read_access,write_access,read_key_b,write_key_b;
} rfid_classic_access_v1;
RFID_API int32_t rfid_classic_decode_v1(uint8_t block,const uint8_t raw[4],rfid_classic_access_v1 *out);
RFID_API int32_t rfid_classic_access_get_v1(rfid_handle h,uint8_t block,rfid_classic_access_v1 *out);
// Both replacement keys are mandatory. Never retry an ambiguous write automatically.
RFID_API int32_t rfid_classic_rekey_v1(rfid_handle h,uint8_t block,const uint8_t expected[4],
                                      const uint8_t a[6],const uint8_t b[6]);
RFID_API int32_t rfid_classic_read(rfid_handle h, uint8_t block, uint8_t data[16]);
RFID_API int32_t rfid_classic_dump_v1(rfid_handle h, uint8_t type, const uint8_t key[6], rfid_dump_v1 *dump);
// Reset returns the raw VersionReg byte after antenna initialization.
RFID_API int32_t rfid_reset(rfid_handle handle, uint8_t *version);
// Slots 0..15: REQA, CL1..3 pairs, HLTA, silent REQA, WUPA, CL1..3 pairs.
// RF errors are returned in error and failed (one-based); API status covers transport.
typedef struct { uint8_t observed, ms, data[5]; } rfid_iso_phase_v1;
typedef struct { uint16_t error; uint8_t failed, version; rfid_iso_phase_v1 phases[16]; } rfid_iso_v1;
RFID_API int32_t rfid_iso_session_v1(rfid_handle handle, rfid_iso_v1 *result);
typedef struct { uint8_t sak, length, uid[10]; } rfid_picc_v1;
typedef struct {
    uint8_t count, truncated, collisions, atqa_collisions;
    rfid_picc_v1 cards[8];
} rfid_inventory_v1;
typedef struct {
    uint8_t phase,level,nvb,irq,error,coll,fifo,framing;
} rfid_inventory_phase_v1;
typedef struct {
    uint8_t count,flags,skipped,dropped;
    rfid_inventory_phase_v1 phases[14];
} rfid_inventory_trace_v1;
RFID_API int32_t rfid_inventory_trace_get_v1(rfid_handle h,rfid_inventory_trace_v1 *result);
RFID_API int32_t rfid_inventory_get_v1(rfid_handle h,rfid_inventory_v1 *result);
RFID_API int32_t rfid_select_uid_v1(rfid_handle h,const uint8_t *uid,uint8_t length,rfid_picc_v1 *result);
enum rfid_model {
    RFID_UNKNOWN, RFID_CLASSIC_MINI, RFID_CLASSIC_1K, RFID_CLASSIC_4K,
    RFID_TYPE2_CANDIDATE, RFID_UL11, RFID_UL21, RFID_NTAG213, RFID_NTAG215, RFID_NTAG216
};
enum rfid_capability {
    RFID_CAP_READ=1, RFID_CAP_WRITE=2, RFID_CAP_CLASSIC_AUTH=4, RFID_CAP_VALUE=8,
    RFID_CAP_VERSION=16, RFID_CAP_FAST_READ=32, RFID_CAP_PASSWORD=64,
    RFID_CAP_COUNTER=128, RFID_CAP_SIGNATURE=256, RFID_CAP_NDEF=512
};
enum rfid_probe { RFID_NOT_PROBED, RFID_VERSION_OK, RFID_NO_REPLY, RFID_NAK };
// Model capabilities only. Access rights and NDEF formatting are not probed.
typedef struct {
    rfid_card_v1 card;
    uint8_t probe,last_page,version[8],model,vendor_id;
    uint16_t unit_bytes,units,user_bytes,capabilities;
} rfid_tag_identity_v1;
RFID_API int32_t rfid_identify_v1(rfid_handle h,rfid_tag_identity_v1 *result);
RFID_API int32_t rfid_scan_v1(rfid_handle handle, rfid_card_v1 *card);
// Scan first. legacy=1 explicitly selects the original Ultralight profile.
typedef struct { uint8_t version[8], last_page; } rfid_type2_info_v1;
RFID_API int32_t rfid_type2_info(rfid_handle h, uint8_t legacy, rfid_type2_info_v1 *info);
// Reads count consecutive pages; capacity is in bytes. Zero fast selects READ.
RFID_API int32_t rfid_type2_read(rfid_handle h, uint8_t first, uint8_t count, uint8_t fast,
                                 uint8_t *data, uint32_t capacity);
RFID_API int32_t rfid_type2_write(rfid_handle h, uint8_t page, const uint8_t data[4]);
typedef struct {
    uint8_t last_page,legacy,auth0,access,auth_limit,read_protected,config_locked;
    uint8_t counter_enabled,counter_protected,static_lock[2],dynamic_lock[3],locked[29];
} rfid_type2_security_v1;
enum { RFID_T2_AUTH0=0, RFID_T2_ACCESS=1 };
RFID_API int32_t rfid_type2_security_get_v1(rfid_handle h,rfid_type2_security_v1 *result);
RFID_API int32_t rfid_type2_policy_v1(rfid_handle h,uint8_t field,uint8_t expected,uint8_t value);
RFID_API int32_t rfid_type2_password_v1(rfid_handle h,const uint8_t password[4]);
RFID_API int32_t rfid_type2_pack_v1(rfid_handle h,const uint8_t pack[2]);
RFID_API int32_t rfid_type2_increment_v1(rfid_handle h,uint8_t index,uint32_t amount);
RFID_API int32_t rfid_type2_tearing_v1(rfid_handle h,uint8_t index,uint8_t *status);
// Irreversible. Exactly one complete hardware lock group.
RFID_API int32_t rfid_type2_lock_permanent_v1(rfid_handle h,uint8_t first,uint8_t last);
RFID_API int32_t rfid_type2_auth(rfid_handle h, const uint8_t password[4], uint8_t pack[2]);
RFID_API int32_t rfid_type2_counter(rfid_handle h, uint8_t index, uint32_t *value);
RFID_API int32_t rfid_type2_signature(rfid_handle h, uint8_t signature[32]);
enum { RFID_NDEF_ABSENT=0x601, RFID_NDEF_MALFORMED=0x602, RFID_NDEF_UNSUPPORTED=0x603 };
enum { RFID_NDEF_RAW=0, RFID_NDEF_TEXT=1, RFID_NDEF_URI=2, RFID_NDEF_MIME=3,
       RFID_NDEF_VCARD=4, RFID_NDEF_WIFI=5, RFID_NDEF_BLUETOOTH=6, RFID_NDEF_POSTER=7,
       RFID_NDEF_MAX=888 };
typedef struct {
    uint16_t count, type_offset, type_len, id_offset, id_len, payload_offset, payload_len, text_len;
    uint8_t tnf, kind;
    char language[64];
    uint8_t text[1332]; // UTF-8 bytes, length-delimited; may contain embedded NUL.
} rfid_ndef_record_v1;
// After Scan and Type2Info. Offsets in decoded records refer to the raw NDEF message.
// Input bytes are length-delimited. See firmware/NDEF.md for per-kind fields.
typedef struct {
    uint16_t size, extra_size, id_size;
    uint8_t kind, data[RFID_NDEF_MAX], extra[255], id[255];
} rfid_ndef_input_v1;
RFID_API int32_t rfid_ndef_build_v1(const rfid_ndef_input_v1 *items,uint16_t count,
                                    uint8_t *dst,uint32_t capacity,uint16_t *length);
RFID_API int32_t rfid_ndef_decode_v2(const uint8_t *msg,uint32_t size,uint16_t index,
                                     rfid_ndef_record_v1 *out);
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
