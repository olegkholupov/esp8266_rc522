#pragma once
#include "rfid.hpp"
#include <QLockFile>
#include <memory>

class LabSession {
    std::unique_ptr<QLockFile> lock;
    std::unique_ptr<rfid::Reader> reader;
public:
    using Snapshot=std::array<uint8_t,64>;
    bool extended=false;
    QString control(uint8_t op,uint16_t a=0,uint16_t b=0);
    QString trace();
    QString open(bool simulate,QString selected);
    void close();
    bool active() const { return bool(reader); }
    rfid::Reader &device() {return *reader;}
    QString selfTest(uint8_t *verdict=nullptr);
    QString spi(unsigned samples,unsigned mhz,unsigned *errors=nullptr);
    QString fifoTest();
    static QString hex(unsigned value,int width=2);
};
