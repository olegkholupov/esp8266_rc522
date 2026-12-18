#include "inspection.h"
#include "rfid.hpp"
#include <QSerialPortInfo>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QSaveFile>
#include <QJsonDocument>
#include <QJsonArray>
#include <QCryptographicHash>
#include <QLockFile>
#include <QStandardPaths>
#include <QRegularExpression>
#include <QThread>
#include <QElapsedTimer>
#include <QUuid>
#include <algorithm>
#include <memory>

namespace {
void require(bool ok, const char *why) {
    if (!ok) throw std::runtime_error(why);
}
QString stamp() { return QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs); }
QString digest(const QByteArray &v) {
    return QString::fromLatin1(QCryptographicHash::hash(v,QCryptographicHash::Sha256).toHex());
}
void save(const QString &path,const QJsonObject &obj) {
    QSaveFile file(path);
    auto bytes=QJsonDocument(obj).toJson();
    require(file.open(QIODevice::WriteOnly) && file.write(bytes)==bytes.size() && file.commit(),
            "Не удалось сохранить файл ОТК");
}
QString uid(const rfid_card_v1 &card) {
    return QString::fromLatin1(QByteArray(reinterpret_cast<const char*>(card.uid),card.length).toHex().toUpper());
}

struct ReferenceTag {
    rfid::Reader &reader;
    bool classic;
    QString expected;
    rfid::Reader::Key key{255,255,255,255,255,255};
    int offset() const { return classic ? 64 : 56; }
    int length() const { return classic ? 16 : 4; }
    void identify(const rfid_card_v1 &c) {
        require(uid(c)==expected && c.sak==(classic ? 8 : 0),"Сменена эталонная метка");
        if (!classic) require(reader.type2Info().last_page==225,"Ожидалась NTAG216");
    }
    void select() {
        identify(reader.scan());
        if (classic) reader.classicAuth(4,key);
    }
    QByteArray image() {
        if (classic) {
            auto d=reader.classicDump(key);
            identify(d.card);
            require(d.count==64 && std::all_of(d.status,d.status+64,[](auto x){return x==0;}),
                    "Неполный дамп Classic");
            return QByteArray(reinterpret_cast<const char*>(d.data),1024);
        }
        select();
        auto a=reader.type2Read(0,226);
        require(a==reader.type2Read(0,226,true),"READ и FAST_READ расходятся");
        return QByteArray(reinterpret_cast<const char*>(a.data()),a.size());
    }
    QByteArray read() {
        select();
        if (classic) {
            auto a=reader.classicRead(4);
            return QByteArray(reinterpret_cast<const char*>(a.data()),16);
        }
        auto a=reader.type2Read(14);
        return QByteArray(reinterpret_cast<const char*>(a.data()),4);
    }
    void write(const QByteArray &value) {
        require(value.size()==length(),"Неверный размер данных");
        select();
        if (classic) {
            std::array<uint8_t,16> b{};
            std::copy_n(value.constData(),b.size(),b.begin());
            reader.classicWrite(4,b);
        } else {
            std::array<uint8_t,4> b{};
            std::copy_n(value.constData(),b.size(),b.begin());
            reader.type2Write(14,b);
        }
    }
};
}

InspectionRunner::InspectionRunner(Settings s) : settings(std::move(s)) {}
QString InspectionRunner::dataPath() {
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)+"/RfidOTK";
}
bool InspectionRunner::valid(const Settings &s) {
    return s.simulation || (QRegularExpression("^[A-F0-9]{8}$").match(s.classic).hasMatch()
        && QRegularExpression("^04[A-F0-9]{12}$").match(s.ntag).hasMatch());
}
QStringList InspectionRunner::ports() {
    QStringList names;
    for (const auto &p : QSerialPortInfo::availablePorts()) {
        if (p.vendorIdentifier()==0x1a86 && p.productIdentifier()==0x7523)
#ifdef Q_OS_WIN
            names<<p.portName();
#else
            names<<p.systemLocation();
#endif
    }
    return names;
}

void InspectionRunner::run() {
    bool result=false;
    try {
        require(valid(settings),"Укажите UID двух эталонов");
        if (settings.simulation) {
            settings.classic="01020304";
            settings.ntag="01020304050607";
            settings.root+="/simulation";
        }
        require(QDir().mkpath(settings.root),"Каталог отчётов недоступен");
        // Shared by GUI and CLI, independent of the chosen report directory.
        QString station=settings.simulation ? settings.root : dataPath();
        require(QDir().mkpath(station),"Каталог станции недоступен");
        QLockFile lock(station+"/station.lock");
        require(lock.tryLock(),"Станция занята");
        do {
            QString port;
            QElapsedTimer wait;
            wait.start();
            while (!cancelled) {
                if (settings.simulation) { port="sim://otk-classic"; break; }
                auto list=ports();
                if (list.size()==1) { port=list.first(); break; }
                emit progress(-1,"WAIT",list.isEmpty() ? "Подключите D1 mini (CH340)" :
                              "Подключено несколько CH340. Оставьте один ридер");
                if (!settings.continuous && wait.elapsed()>30000) break;
                QThread::msleep(500);
            }
            if (cancelled || port.isEmpty()) { result=false; break; }
            if (!settings.simulation) {
                QThread::msleep(1200);
                if (cancelled) break;
                if (ports()!=QStringList{port}) continue;
            }
            result=inspect(port);
            if (!settings.continuous || settings.simulation) break;
            while (!cancelled && ports().contains(port)) QThread::msleep(400);
        } while (!cancelled);
    } catch (const std::exception &e) {
        emit progress(-1,"FAIL",QString::fromUtf8(e.what()));
        result=false;
    }
    emit finished(result);
}

bool InspectionRunner::inspect(const QString &port) {
    QString id=QUuid::createUuid().toString(QUuid::WithoutBraces);
    QString journal=(settings.simulation ? settings.root : dataPath())+"/pending.json";
    QJsonObject report{{"started",stamp()},{"port",port},{"simulation",settings.simulation},{"id",id}};
    QJsonArray steps;
    int row=0;
    auto step=[&](QString text) {
        steps.append(QJsonObject{{"step",row},{"time",stamp()},{"detail",text}});
        emit progress(row++,"OK",text);
    };
    bool pass=false;
    try {
        emit progress(0,"START",port);
        rfid::Reader device(port.toUtf8().constData());
        device.ping();
        auto info=device.info();
        require(info.protocol==1 && bool(info.simulated)==settings.simulation,"Неверный протокол или режим");
        auto chip=device.chip();
        require(settings.simulation || chip.id,"Нет идентификатора ESP8266");
        report["chip"]=QString::number(chip.id,16);
        report["firmware"]=QString("%1.%2.%3").arg(info.major).arg(info.minor).arg(info.patch);
        require(info.major==0 && info.minor>=5,"Требуется прошивка 0.5.0 или новее в серии 0.x");
        step(QString("%1 · ESP %2 · FW %3").arg(port,report["chip"].toString(),report["firmware"].toString()));
        auto pins=device.hardware();
        auto flash=device.flash();
        require(device.board().id==1 && flash.megabytes==4 && flash.map==4 &&
                pins.cs==4 && pins.reset==16 && pins.irq==5 && pins.sck==14 && pins.miso==12 && pins.mosi==13,
                "Профиль не соответствует D1 mini default");
        require(settings.simulation || ((flash.id>>16)&255)==0x16,"Не подтверждена Flash 4 МБ");
        step("D1 mini · default · Flash 4 МБ");
        auto version=device.reset();
        require((version==0x82 || version==0x91 || version==0x92) && device.reset()==version,"Нестабильный VersionReg");
        step("VersionReg 0x"+QString::number(version,16).toUpper()+" · два сброса");
        auto test=[&](bool classic,bool recovery) {
            QString name=classic ? "Classic 1K" : "NTAG216";
            QString expected=classic ? settings.classic : settings.ntag;
            std::unique_ptr<rfid::Reader> virt;
            if (settings.simulation && !classic) virt=std::make_unique<rfid::Reader>("sim://ntag216");
            ReferenceTag tag{virt ? *virt : device,classic,expected};
            emit progress(row,"WAIT",(recovery ? "Восстановление. " : "")+QString("Приложите %1 · %2").arg(name,expected));
            QElapsedTimer wait;
            wait.start();
            while (true) {
                require(!cancelled,"Проверка остановлена");
                require(wait.elapsed()<60000,"Истекло время ожидания эталона");
                try {
                    auto card=tag.reader.scan();
                    if (uid(card)==expected) { tag.identify(card); break; }
                } catch (const rfid::Error &e) {
                    if (e.code!=RFID_NO_CARD && e.code!=RFID_CARD_TIMEOUT) throw;
                }
                QThread::msleep(200);
            }
            QByteArray original(tag.length(),0);
            QByteArray pattern(tag.length(),char(0xa5));
            auto restore=[&](const QString &hash) {
                auto data=tag.read();
                require(data==original || data==pattern,"Содержимое изменено извне. Требуется ручная проверка");
                if (data!=original) tag.write(original);
                require(digest(tag.image())==hash,"Дамп после восстановления не совпал");
                require(QFile::remove(journal),"Журнал восстановления не закрыт");
            };
            if (recovery) {
                QFile f(journal);
                require(f.open(QIODevice::ReadOnly),"Журнал недоступен");
                auto record=QJsonDocument::fromJson(f.readAll()).object();
                f.close();
                require(record["uid"].toString()==expected && record["sha256"].toString().size()==64
                        && record["original"].toString()==original.toHex(),"Неверные данные журнала");
                restore(record["sha256"].toString());
                return;
            }
            auto before=tag.image();
            require(before.mid(tag.offset(),tag.length())==original,"Тестовая область не пуста");
            if (classic) require(before.mid(118,3).toHex()=="ff0780","Права сектора 1 не соответствуют эталону");
            else {
                require(before.mid(12,4).toHex()=="e1106d00" && !(before[11]&0x40),"Проверьте CC и блокировку страницы 14");
                // Test page must follow the end of the NDEF message.
                auto n=tag.reader.readNdef();
                require(before[16]==3 && n.raw.size()<=37 && uint8_t(before[17])==n.raw.size()
                    && uint8_t(before[18+n.raw.size()])==254,"Страница 14 не подтверждена как свободная");
            }
            step(name+" · UID и дамп проверены");
            require(!cancelled && tag.read()==original && !cancelled,"Проверка остановлена или метка изменена");
            auto hash=digest(before);
            save(journal,{{"uid",expected},{"classic",classic},{"original",QString::fromLatin1(original.toHex())},
                          {"sha256",hash},{"run",id}});
            emit progress(row,"WAIT","Не убирайте метку. Запись и восстановление");
            try {
                tag.write(pattern);
                auto changed=before;
                changed.replace(tag.offset(),tag.length(),pattern);
                require(tag.image()==changed,"Контрольная запись не совпала");
            } catch (...) {
                restore(hash);
                throw;
            }
            restore(hash);
            step(name+" · запись и восстановление подтверждены");
        };
        if (QFile::exists(journal)) {
            QFile f(journal);
            require(f.open(QIODevice::ReadOnly),"Журнал недоступен");
            auto obj=QJsonDocument::fromJson(f.readAll()).object();
            f.close();
            require(obj["classic"].isBool(),"Повреждён журнал восстановления");
            test(obj["classic"].toBool(),true);
            throw std::runtime_error("Эталон восстановлен. Повторите полный цикл");
        }
        test(true,false);
        test(false,false);
        device.ping();
        require(!cancelled,"Проверка остановлена");
        pass=true;
    } catch (const std::exception &e) {
        report["failedStep"]=row;
        report["error"]=QString::fromUtf8(e.what());
        emit progress(row,"FAIL",report["error"].toString());
    }
    bool pending=QFile::exists(journal);
    pass=pass && !pending;
    QString verdict=pending ? "RECOVERY" : !pass ? "FAIL" : settings.simulation ? "SIMULATED" : "PASS";
    report["result"]=verdict;
    report["steps"]=steps;
    report["finished"]=stamp();
    QString path=settings.root+"/"+QDateTime::currentDateTimeUtc().toString("yyyyMMdd-HHmmss")+"-"+id+".json";
    save(path,report);
    emit progress(-1,verdict,path);
    return pass;
}
