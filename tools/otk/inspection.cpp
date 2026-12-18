#include "reference.h"
using namespace otk;
InspectionRunner::InspectionRunner(Settings s) : settings(std::move(s)) {}
QString InspectionRunner::dataPath() {
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)+"/RfidOTK";
}
bool InspectionRunner::valid(const Settings &s) {
    if (s.simulation ? !s.port.isEmpty() : !validPort(s.port)) return false;
    return s.simulation || s.profile=="quick" || (QRegularExpression("^[A-F0-9]{8}$").match(s.classic).hasMatch()
        && QRegularExpression("^04[A-F0-9]{12}$").match(s.ntag).hasMatch());
}
bool InspectionRunner::validPort(const QString &port) {
#ifdef Q_OS_WIN
    return QRegularExpression("^COM[1-9][0-9]*$",QRegularExpression::CaseInsensitiveOption).match(port).hasMatch();
#else
    return port.startsWith("/dev/") && !port.contains("..");
#endif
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
        const QString port=settings.simulation ? "sim://otk-classic" : settings.port;
        if (settings.profile=="legacy") result=inspect(port);
        else {
            code=accept(port);
            result=code==0;
        }
    } catch (const std::exception &e) {
        if (settings.profile!="legacy") code=5;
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
                auto snapshot=tag.image();
                snapshot.replace(tag.offset(),tag.length(),original);
                require(digest(snapshot)==hash,"Данные вне области восстановления изменились");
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
