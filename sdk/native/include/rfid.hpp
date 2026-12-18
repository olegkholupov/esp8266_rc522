#pragma once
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
    rfid_card_v1 scan() {
        rfid_card_v1 card{};
        check(rfid_scan_v1(handle,&card));
        return card;
    }
    using Key = std::array<uint8_t,6>;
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
    NdefMessage readNdef() {
        NdefMessage message;
        message.raw.resize(RFID_NDEF_MAX);
        uint16_t size=0;
        check(rfid_ndef_read_v1(handle,message.raw.data(),RFID_NDEF_MAX,&size));
        message.raw.resize(size);
        rfid_ndef_record_v1 record{};
        do {
            check(rfid_ndef_decode_v1(message.raw.data(),size,
                  static_cast<uint16_t>(message.records.size()),&record));
            message.records.push_back(record);
        } while (message.records.size()<record.count);
        return message;
    }
    void provision(uint32_t chip,const rfid_identity_v1 &v) { check(rfid_factory_provision_v1(handle,chip,&v)); }
    rfid_config_v1 config() { rfid_config_v1 v{}; check(rfid_config_get_v1(handle,&v)); return v; }
    void validateConfig(const rfid_config_v1 &v) { check(rfid_config_validate_v1(handle,&v)); }
    void applyConfig(const rfid_config_v1 &v) { check(rfid_config_apply_v1(handle,&v)); }
    rfid_factory_v1 factory() { rfid_factory_v1 v{}; check(rfid_factory_get_v1(handle,&v)); return v; }
    rfid_npart_v1 configStatus() { rfid_npart_v1 v{}; check(rfid_config_status_v1(handle,&v)); return v; }
    void saveConfig() { check(rfid_config_save(handle)); }
    void reloadConfig() { check(rfid_config_reload(handle)); }
    void resetConfig() { check(rfid_config_reset(handle)); }
    void reboot() { check(rfid_reboot(handle)); }
    void ping() { check(rfid_ping(handle)); }
    rfid_info_v1 info() {
        rfid_info_v1 result{};
        check(rfid_get_info_v1(handle, &result));
        return result;
    }
};
}
