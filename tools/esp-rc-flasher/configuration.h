#pragma once
#include "rfid.hpp"
#include <QString>
#include <memory>

namespace config {
struct Values : rfid_config_v1 { uint8_t led=255; rfid_poll_v1 poll{}; }; // 255 means legacy profile.
enum class Op { Read, Apply, Save, Reload, Defaults, Reboot };
struct Snapshot {
    QString port, firmware;
    uint32_t chip{};
    Values values{};
    rfid_hardware_v1 pins{};
    rfid_npart_v1 state{};
    rfid_factory_v1 factory{};
};
bool equal(const Values &a,const Values &b);
QString validate(const Values &v);
Values load(const QString &path);
void store(const QString &path,const Values &v);

class Session {
    std::unique_ptr<rfid::Reader> simulator;
public:
    Snapshot run(bool simulate,Op op,const Snapshot &previous,const Values &draft,QString selected={});
};
}
