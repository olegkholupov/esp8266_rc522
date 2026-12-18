#pragma once
#include <utility>
#include "rfid.h"
#include <stdexcept>
#include <string>
#include <array>
#include <vector>

namespace rfid {
class Error : public std::runtime_error {
public:
    const int32_t code;
    explicit Error(int32_t value) : std::runtime_error("RFID error " + std::to_string(value)), code(value) {}
};
class Reader {
    rfid_handle handle = nullptr;
    static void check(int32_t code) {
        if (code) throw Error(code);
    }
public:
    explicit Reader(const char *port) { check(rfid_open(port, &handle)); }
    Reader(const Reader&) = delete;
    Reader& operator=(const Reader&) = delete;
    ~Reader() { rfid_close(handle); }
    rfid_board_v1 board() {
        rfid_board_v1 result{};
        check(rfid_get_board_v1(handle, &result));
        return result;
    }
    rfid_hardware_v1 hardware() {
        rfid_hardware_v1 result{};
        check(rfid_get_hardware_v1(handle, &result));
        return result;
    }
    rfid_chip_v1 chip() {
        rfid_chip_v1 result{};
        check(rfid_get_chip_v1(handle, &result));
        return result;
    }
    rfid_flash_v1 flash() {
        rfid_flash_v1 result{};
        check(rfid_get_flash_v1(handle, &result));
        return result;
    }
    uint8_t reset() {
        uint8_t version{};
        check(rfid_reset(handle,&version));
        return version;
    }
    rfid_iso_v1 isoSession() {
        rfid_iso_v1 session{};
        check(rfid_iso_session_v1(handle,&session));
        return session;
    }
    rfid_inventory_trace_v1 inventoryTrace() {
        rfid_inventory_trace_v1 v{};
        check(rfid_inventory_trace_get_v1(handle,&v));
        return v;
    }
    rfid_inventory_v1 inventory() {
        rfid_inventory_v1 v{};
        check(rfid_inventory_get_v1(handle,&v));
        return v;
    }
    rfid_picc_v1 selectUid(const uint8_t *uid,size_t length) {
        if (length>10) throw Error(RFID_INVALID);
        rfid_picc_v1 card{};
        check(rfid_select_uid_v1(handle,uid,uint8_t(length),&card));
        return card;
    }
    rfid_tag_identity_v1 identify() {
        rfid_tag_identity_v1 v{};
        check(rfid_identify_v1(handle,&v));
        return v;
    }
    rfid_card_v1 scan() {
        rfid_card_v1 card{};
        check(rfid_scan_v1(handle,&card));
        return card;
    }
    using Key = std::array<uint8_t,6>;
    using AccessBytes = std::array<uint8_t,4>;
    static rfid_classic_access_v1 classicDecode(uint8_t block,const AccessBytes &raw) {
        rfid_classic_access_v1 v{};
        check(rfid_classic_decode_v1(block,raw.data(),&v));
        return v;
    }
    rfid_classic_access_v1 classicAccess(uint8_t block) {
        rfid_classic_access_v1 v{};
        check(rfid_classic_access_get_v1(handle,block,&v));
        return v;
    }
    void classicRekey(uint8_t block,const AccessBytes &expected,const Key &a,const Key &b) {
        check(rfid_classic_rekey_v1(handle,block,expected.data(),a.data(),b.data()));
    }
    void classicAuth(uint8_t block, const Key &key, uint8_t type=RFID_KEY_A) {
        check(rfid_classic_auth(handle,block,type,key.data()));
    }
    void classicIncrement(uint8_t block, int32_t amount) {
        check(rfid_classic_increment(handle,block,amount));
    }
    void classicDecrement(uint8_t block, int32_t amount) {
        check(rfid_classic_decrement(handle,block,amount));
    }
    void classicRestore(uint8_t block) {
        check(rfid_classic_restore(handle,block));
    }
    void classicTransfer(uint8_t block) {
        check(rfid_classic_transfer(handle,block));
    }
    void classicWrite(uint8_t block, const std::array<uint8_t,16> &data) {
        check(rfid_classic_write(handle,block,data.data()));
    }
    std::array<uint8_t,16> classicRead(uint8_t block) {
        std::array<uint8_t,16> data{};
        check(rfid_classic_read(handle,block,data.data()));
        return data;
    }
    rfid_dump_v1 classicDump(const Key &key, uint8_t type=RFID_KEY_A) {
        rfid_dump_v1 dump{};
        int status=rfid_classic_dump_v1(handle,type,key.data(),&dump);
        if (status!=RFID_PARTIAL) check(status);
        return dump;
    }
    rfid_type2_info_v1 type2Info(bool legacy=false) {
        rfid_type2_info_v1 info{};
        check(rfid_type2_info(handle,legacy,&info));
        return info;
    }
    std::vector<uint8_t> type2Read(uint8_t first, uint8_t count=1, bool fast=false) {
        std::vector<uint8_t> data(4u*count);
        check(rfid_type2_read(handle,first,count,fast,data.data(),4u*count));
        return data;
    }
    void type2Write(uint8_t page, const std::array<uint8_t,4> &data) {
        check(rfid_type2_write(handle,page,data.data()));
    }
    std::array<uint8_t,2> type2Auth(const std::array<uint8_t,4> &password) {
        std::array<uint8_t,2> pack{};
        check(rfid_type2_auth(handle,password.data(),pack.data()));
        return pack;
    }
    rfid_type2_security_v1 type2Security() {
        rfid_type2_security_v1 v{};
        check(rfid_type2_security_get_v1(handle,&v));
        return v;
    }
    void type2Policy(uint8_t field,uint8_t expected,uint8_t value) {
        check(rfid_type2_policy_v1(handle,field,expected,value));
    }
    void type2Password(const std::array<uint8_t,4> &pwd) {
        check(rfid_type2_password_v1(handle,pwd.data()));
    }
    void type2Pack(const std::array<uint8_t,2> &pack) {
        check(rfid_type2_pack_v1(handle,pack.data()));
    }
    void type2LockPermanent(uint8_t first,uint8_t last) {
        check(rfid_type2_lock_permanent_v1(handle,first,last));
    }
    void type2Increment(uint8_t index,uint32_t amount) {
        check(rfid_type2_increment_v1(handle,index,amount));
    }
    uint8_t type2Tearing(uint8_t index) {
        uint8_t status{};
        check(rfid_type2_tearing_v1(handle,index,&status));
        return status;
    }
    uint32_t type2Counter(uint8_t index=2) {
        uint32_t value{};
        check(rfid_type2_counter(handle,index,&value));
        return value;
    }
    std::array<uint8_t,32> type2Signature() {
        std::array<uint8_t,32> signature{};
        check(rfid_type2_signature(handle,signature.data()));
        return signature;
    }
    struct NdefMessage {
        std::vector<uint8_t> raw;
        std::vector<rfid_ndef_record_v1> records;
    };
    void formatNdef(bool allowInitCc=false) {
        check(rfid_ndef_format_v1(handle,allowInitCc));
    }
    void writeNdef(const std::vector<uint8_t> &raw) {
        if (raw.size()>RFID_NDEF_MAX) throw std::invalid_argument("NDEF too large");
        check(rfid_ndef_write_v1(handle,raw.data(),uint32_t(raw.size())));
    }
    void writeNdefText(const std::string &text, const std::string &language="en") {
        if (text.size()>RFID_NDEF_MAX || language.find(char(0))!=std::string::npos)
            throw std::invalid_argument("Invalid NDEF arguments");
        check(rfid_ndef_write_text_v1(handle,language.c_str(),
              reinterpret_cast<const uint8_t*>(text.data()),uint32_t(text.size())));
    }
    void writeNdefUri(const std::string &uri) {
        if (uri.find(char(0))!=std::string::npos) throw std::invalid_argument("Embedded NUL");
        check(rfid_ndef_write_uri_v1(handle,uri.c_str()));
    }
    static std::vector<uint8_t> buildNdef(const std::vector<rfid_ndef_input_v1> &items) {
        if (items.empty() || items.size()>RFID_NDEF_MAX/4) throw Error(RFID_INVALID);
        std::vector<uint8_t> raw(RFID_NDEF_MAX);
        uint16_t length{};
        check(rfid_ndef_build_v1(items.data(),uint16_t(items.size()),raw.data(),RFID_NDEF_MAX,&length));
        raw.resize(length);
        return raw;
    }
    NdefMessage readNdef() {
        NdefMessage message;
        message.raw.resize(RFID_NDEF_MAX);
        uint16_t size=0;
        check(rfid_ndef_read_v1(handle,message.raw.data(),RFID_NDEF_MAX,&size));
        message.raw.resize(size);
        return decodeNdef(std::move(message.raw));
    }
    static NdefMessage decodeNdef(std::vector<uint8_t> raw) {
        if (raw.empty() || raw.size()>RFID_NDEF_MAX) throw Error(RFID_INVALID);
        NdefMessage message{std::move(raw),{}};
        auto size=uint32_t(message.raw.size());
        rfid_ndef_record_v1 record{};
        do {
            check(rfid_ndef_decode_v2(message.raw.data(),size,
                  static_cast<uint16_t>(message.records.size()),&record));
            message.records.push_back(record);
        } while (message.records.size()<record.count);
        return message;
    }
    void labBegin() { check(rfid_diag_begin(handle)); }
    void labEnd() { check(rfid_diag_end(handle)); }
    rfid_control_v1 control(uint8_t op=RFID_LAB_STATUS,uint16_t a=0,uint16_t b=0) {
        rfid_control_v1 v{};
        check(rfid_diag_control(handle,op,a,b,&v));
        return v;
    }
    void traceStart() {check(rfid_diag_trace_start(handle));}
    rfid_trace_v1 traceStop() {
        rfid_trace_v1 v{};
        check(rfid_diag_trace_stop(handle,&v));
        return v;
    }
    void labKeep() { check(rfid_diag_keep(handle)); }
    std::array<uint8_t,64> registers() {
        std::array<uint8_t,64> v{};
        check(rfid_diag_snapshot(handle,v.data()));
        return v;
    }
    uint8_t reg(uint8_t addr) {
        uint8_t v;
        check(rfid_diag_read(handle,addr,&v));
        return v;
    }
    uint8_t modify(uint8_t addr,uint8_t mask,uint8_t bits) {
        uint8_t v;
        check(rfid_diag_modify(handle,addr,mask,bits,&v));
        return v;
    }
    void fifoWrite(const uint8_t *p,uint32_t n) { check(rfid_diag_fifo_write(handle,p,n)); }
    void fifoRead(uint8_t *p,uint32_t n) { check(rfid_diag_fifo_read(handle,p,n)); }
    void fifoFlush() { check(rfid_diag_flush(handle)); }
    uint16_t crcA(const uint8_t *p,uint32_t n) {
        uint16_t v;
        check(rfid_diag_crc(handle,p,n,&v));
        return v;
    }
    rfid_selftest_v1 selfTest() {
        rfid_selftest_v1 v{};
        check(rfid_diag_selftest(handle,&v));
        return v;
    }
    rfid_spi_v1 spiTest(uint8_t mhz,uint32_t samples) {
        rfid_spi_v1 v{};
        check(rfid_diag_spi(handle,mhz,samples,&v));
        return v;
    }
    void provision(uint32_t chip,const rfid_identity_v1 &v) { check(rfid_factory_provision_v1(handle,chip,&v)); }
    rfid_config_v1 config() { rfid_config_v1 v{}; check(rfid_config_get_v1(handle,&v)); return v; }
    void validateConfig(const rfid_config_v1 &v) { check(rfid_config_validate_v1(handle,&v)); }
    std::pair<uint8_t,bool> led() {
        uint8_t mask,on;
        check(rfid_led_get(handle,&mask,&on));
        return {mask,on!=0};
    }
    void applyConfig(const rfid_config_v1 &v,uint8_t mask) { check(rfid_config_apply_led_v1(handle,&v,mask)); }
    void applyConfig(const rfid_config_v1 &v) { check(rfid_config_apply_v1(handle,&v)); }
    rfid_factory_v1 factory() { rfid_factory_v1 v{}; check(rfid_factory_get_v1(handle,&v)); return v; }
    rfid_npart_v1 configStatus() { rfid_npart_v1 v{}; check(rfid_config_status_v1(handle,&v)); return v; }
    rfid_poll_v1 polling() {rfid_poll_v1 v{}; check(rfid_poll_get_v1(handle,&v)); return v;}
    void applyPolling(const rfid_poll_v1 &v) {check(rfid_poll_apply_v1(handle,&v));}
    void applyConfig(const rfid_config_v1 &v,uint8_t mask,const rfid_poll_v1 &poll) {
        check(rfid_config_apply_all_v1(handle,&v,mask,&poll));
    }
    void watchMulti() {check(rfid_watch_multi(handle));}
    void watchBegin() {check(rfid_watch_begin(handle));}
    void watchEnd() {check(rfid_watch_end(handle));}
    rfid_event_v1 waitEvent(uint32_t ms=1000) {
        rfid_event_v1 e{};
        check(rfid_wait_event_v1(handle,ms,&e));
        return e;
    }
    void saveConfig() { check(rfid_config_save(handle)); }
    void reloadConfig() { check(rfid_config_reload(handle)); }
    void resetConfig() { check(rfid_config_reset(handle)); }
    void reboot() { check(rfid_reboot(handle)); }
    void simulateTag(uint8_t kind) { check(rfid_sim_tag(handle,kind)); }
    void ping() { check(rfid_ping(handle)); }
    rfid_info_v1 info() {
        rfid_info_v1 result{};
        check(rfid_get_info_v1(handle, &result));
        return result;
    }
};
}
