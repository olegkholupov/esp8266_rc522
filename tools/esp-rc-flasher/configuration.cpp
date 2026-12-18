#include "configuration.h"
#include "inspection.h"
#include <QDir>
#include <QFile>
#include <QSaveFile>
#include <QLockFile>
#include <QJsonDocument>
#include <QThread>
#include <cstring>

namespace config {
static void require(bool valid,const QString &message) {
    if (!valid) throw std::runtime_error(message.toStdString());
}
bool equal(const Values &a,const Values &b) { return !std::memcmp(&a,&b,sizeof a); }
QString validate(const Values &v) {
    if (!v.name[0] || v.name[15]) return "Имя должно содержать от 1 до 15 символов ASCII";
    for (char ch:v.name) {
        if (!ch) break;
        if (ch<32 || ch>126) return "Допустимы только печатные символы ASCII";
    }
    if ((v.cs!=4 && v.cs!=5 && v.cs!=16) ||
        (v.reset!=4 && v.reset!=5 && v.reset!=16 && v.reset!=255) ||
        (v.irq!=4 && v.irq!=5 && v.irq!=255)) return "Недопустимый GPIO";
    if (v.cs==v.reset || v.cs==v.irq || (v.reset!=255 && v.reset==v.irq))
        return "Выберите разные GPIO для CS, RST и IRQ";
    if ((v.gain!=255 && v.gain>7) || v.timeout_ms<25 || v.timeout_ms>100 ||
        (v.spi_mhz!=1 && v.spi_mhz!=2 && v.spi_mhz!=4) ||
        (v.cpu_mhz!=80 && v.cpu_mhz!=160)) return "Параметр вне диапазона NPART";
    return {};
}
Values load(const QString &path) {
    QFile f(path);
    require(f.open(QIODevice::ReadOnly) && f.size()<=4096,"Файл недоступен или превышает 4 КиБ");
    const auto obj=QJsonDocument::fromJson(f.read(4097)).object();
    require(obj.size()==10 && obj["format"]=="esp-rc-config/1" && obj["board"]=="d1_mini",
            "Нужен профиль esp-rc-config/1 для D1 mini");
    auto byte=[&](QString key) {
        int n=obj[key].toInt(-1);
        require(n>=0 && n<=255,"Недопустимое поле "+key);
        return uint8_t(n);
    };
    Values v{};
    auto name=obj["name"].toString();
    require(!name.isEmpty() && name.size()<=15 && !name.contains(QChar(0)) &&
            name==QString::fromLatin1(name.toLatin1()),"Недопустимое имя");
    std::memcpy(v.name,name.toLatin1().constData(),name.size());
    v.gain=byte("gain"); v.timeout_ms=byte("timeout_ms");
    v.spi_mhz=byte("spi_mhz"); v.cpu_mhz=byte("cpu_mhz");
    v.cs=byte("cs"); v.reset=byte("reset"); v.irq=byte("irq");
    auto error=validate(v);
    require(error.isEmpty(),error);
    return v;
}
void store(const QString &path,const Values &v) {
    auto error=validate(v);
    require(error.isEmpty(),error);
    QJsonObject obj{{"format","esp-rc-config/1"},{"board","d1_mini"},{"name",QString::fromLatin1(v.name)},
        {"gain",v.gain},{"timeout_ms",v.timeout_ms},{"spi_mhz",v.spi_mhz},
        {"cpu_mhz",v.cpu_mhz},{"cs",v.cs},{"reset",v.reset},{"irq",v.irq}};
    auto data=QJsonDocument(obj).toJson();
    QSaveFile f(path);
    require(f.open(QIODevice::WriteOnly) && f.write(data)==data.size() && f.commit(),
            "Не удалось сохранить файл");
}
static Snapshot read(rfid::Reader &r,QString port,bool simulate) {
    auto info=r.info();
    require(bool(info.simulated)==simulate && info.protocol==1 && info.major==0 && info.minor>=7
            && r.board().id==1,"Требуется D1 mini с прошивкой 0.7.x или новее в серии 0.x");
    Snapshot s;
    s.port=port;
    s.firmware=QString("%1.%2.%3").arg(info.major).arg(info.minor).arg(info.patch);
    s.chip=r.chip().id;
    s.state=r.configStatus();
    require(s.state.schema==1 && s.state.slot<=2 && (simulate || s.chip),"Неизвестная схема или Chip ID");
    s.factory=r.factory();
    s.pins=r.hardware();
    s.values=r.config();
    require(validate(s.values).isEmpty(),"Некорректная конфигурация устройства");
    return s;
}
Snapshot Session::run(bool simulate,Op op,const Snapshot &previous,const Values &draft) {
    std::unique_ptr<QLockFile> lock;
    std::unique_ptr<rfid::Reader> device;
    QString port="sim://";
    if (simulate) {
        if (!simulator) {
            simulator=std::make_unique<rfid::Reader>("sim://");
            simulator->provision(0,{"SIM-0001","ESP-RC D1 mini","1","SIM","2026-12-18"});
        }
    } else {
        const auto root=InspectionRunner::dataPath();
        require(QDir().mkpath(root),"Нет доступа к каталогу станции");
        lock=std::make_unique<QLockFile>(root+"/station.lock");
        require(lock->tryLock(),"Станция занята");
        auto ports=InspectionRunner::ports();
        require(ports.size()==1,"Подключите один D1 mini с CH340");
        port=ports.first();
        device=std::make_unique<rfid::Reader>(port.toUtf8().constData());
    }
    auto &r=simulate ? *simulator : *device;
    auto now=read(r,port,simulate);
    if (op==Op::Read) return now;
    require(previous.port==port && previous.chip==now.chip && previous.firmware==now.firmware &&
        previous.state.generation==now.state.generation && previous.state.flags==now.state.flags &&
        equal(previous.values,now.values),"Устройство или параметры изменились. Прочитайте их заново");
    switch (op) {
    case Op::Apply:
        r.validateConfig(draft);
        r.applyConfig(draft);
        break;
    case Op::Save:
        require(equal(draft,now.values) && !(now.state.flags&RFID_NPART_READ_ONLY),
                "Сначала примените настройки и проверьте доступность Flash");
        r.saveConfig();
        break;
    case Op::Reload: r.reloadConfig(); break;
    case Op::Defaults: r.resetConfig(); break;
    case Op::Reboot:
        require(!(now.state.flags&RFID_DIRTY),"Сначала сохраните или отмените изменения RAM");
        r.reboot();
        if (!simulate) QThread::msleep(2000);
        r.ping();
        break;
    default: throw std::runtime_error("Неизвестная операция");
    }
    auto after=read(r,port,simulate);
    require(after.chip==now.chip,"Сменилось устройство");
    if (op==Op::Apply || op==Op::Save || op==Op::Reboot)
        require(equal(after.values,draft),"Параметры не совпали после операции");
    if (op==Op::Save)
        require(!(after.state.flags&RFID_DIRTY) && after.state.slot &&
                (after.state.valid_mask&(1u<<after.state.slot)),"Запись Flash не подтверждена");
    if (op==Op::Reboot)
        require(!(after.state.flags&RFID_REBOOT_REQUIRED) && after.pins.irq==draft.irq &&
                after.pins.cs==draft.cs && after.pins.reset==draft.reset,"GPIO не применены");
    return after;
}
}
