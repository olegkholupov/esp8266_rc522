#include "registry.h"
#include "protocol.h"
#include "reference.h"
#include <QSettings>
#include <QSet>
#include <cstring>
#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <bcrypt.h>
#endif

namespace otk {
namespace {
QString uuid() {return QUuid::createUuid().toString(QUuid::WithoutBraces);}
QString str(const QJsonObject &o,const QString &key) {return o.value(key).toString();}
QString field(const QJsonObject &o,const QString &key) {
    auto v=str(o,key).trimmed();
    require(!v.isEmpty() && v.size()<=128,"Заполните обязательные поля");
    return v;
}
QByteArray compact(const QJsonObject &o) {return QJsonDocument(o).toJson(QJsonDocument::Compact);}
QString slug(QString v) {
    require(QRegularExpression("^[A-Z0-9][A-Z0-9_-]{0,47}$").match(v).hasMatch(),"ID эталона — до 48 знаков A–Z, 0–9, _ и -");
    return v;
}
bool verifySignature(const QByteArray &pub,const QByteArray &body,QByteArray sig) {
#ifdef Q_OS_WIN
    if (pub.size()!=64 || sig.size()!=64) return false;
    BCRYPT_ALG_HANDLE alg=nullptr;
    if (BCryptOpenAlgorithmProvider(&alg,BCRYPT_ECDSA_P256_ALGORITHM,nullptr,0)<0) return false;
    BCRYPT_ECCKEY_BLOB header{BCRYPT_ECDSA_PUBLIC_P256_MAGIC,32};
    QByteArray blob(reinterpret_cast<const char*>(&header),sizeof header);
    blob.append(pub);
    auto hash=QCryptographicHash::hash(body,QCryptographicHash::Sha256);
    BCRYPT_KEY_HANDLE key=nullptr;
    bool ok=false;
    if (BCryptImportKeyPair(alg,nullptr,BCRYPT_ECCPUBLIC_BLOB,&key,
                            reinterpret_cast<PUCHAR>(blob.data()),blob.size(),0)>=0) {
        ok=BCryptVerifySignature(key,nullptr,reinterpret_cast<PUCHAR>(hash.data()),32,
                                 reinterpret_cast<PUCHAR>(sig.data()),64,0)>=0;
        BCryptDestroyKey(key);
    }
    BCryptCloseAlgorithmProvider(alg,0);
    return ok;
#else
    return false;
#endif
}
bool validSignature(QString hex) {
    auto bytes=QByteArray::fromHex(hex.toLatin1());
    return bytes.size()==64 && QString::fromLatin1(bytes.toHex())==hex &&
           bytes!=QByteArray(64,bytes.front());
}
QString evaluate(const QJsonObject &candidate) {
    auto cycles=candidate["cycles"].toArray();
    if (cycles.size()>15) return "INVESTIGATION";
    QSet<QString> ids,serials,chips,modules,reports;
    QMap<QString,int> count;
    QMap<QString,QString> identity;
    for (auto v:cycles) {
        auto c=v.toObject();
        auto id=str(c,"id"),module=str(c,"module"),serial=str(c,"serial"),chip=str(c,"chip");
        if (id.isEmpty() || ids.contains(id) || module.isEmpty() || chip.isEmpty() || serial.isEmpty() ||
            c["simulation"]!=candidate["simulation"] || c["powerConfirmed"]!=true ||
            c["versionReg"]!="82" || c["firmware"]!=candidate["firmware"] || c["spiMHz"]!=candidate["spiMHz"] ||
            c["ok"]!=true || str(c,"operator").isEmpty() || c["samples"].toArray().size()!=10)
            return "INVESTIGATION";
        ids.insert(id);
        if (!modules.contains(module)) {
            if (serials.contains(serial) || chips.contains(chip) ||
                (modules.size()==3 && ids.size()!=10)) return "INVESTIGATION";
            modules.insert(module); serials.insert(serial); chips.insert(chip);
            identity[module]=serial+"/"+chip;
        }
        if (identity[module]!=serial+"/"+chip || ++count[module]>3 ||
            c["cycle"]!=count[module] || str(c,"sdkBuild").isEmpty()) return "INVESTIGATION";
        for (auto sample:c["samples"].toArray()) {
            auto a=sample.toObject();
            if (a["versionReg"]!="82" || a["sdkVerdict"]!="UNKNOWN" ||
                a["sha256"]!=candidate["sha256"] || a["signatureHex"]!=candidate["signatureHex"] || !validSignature(str(a,"signatureHex")))
                return "INVESTIGATION";
        }
        if (count[module]==3) {
            auto report=str(c,"standardRun");
            if ((!candidate["simulation"].toBool() && str(c,"reportHash").size()!=64) ||
                report.isEmpty() || reports.contains(report)) return "INVESTIGATION";
            reports.insert(report);
        }
    }
    if (reports.size()==5 && cycles.size()==15) return "VERIFIED";
    return reports.size()>=3 ? "FROZEN":"DRAFT";
}
void validateEvidence(const QJsonObject &c,bool sim) {
    require(c["format"]=="esp-rc-reference/1" && c["simulation"]==sim && c["versionReg"]=="82" &&
        c["method"]=="MFRC522-SELF-1" && (c["firmware"]=="0.9.0" || c["firmware"]=="0.10.0" || c["firmware"]=="0.11.0" || c["firmware"]=="0.12.0" || c["firmware"]=="0.12.1" || c["firmware"]=="0.13.0" || c["firmware"]=="0.14.0" || c["firmware"]=="0.15.0" || c["firmware"]=="0.16.0") &&
        c["revision"].toInt()>0 && (c["spiMHz"]==1 || c["spiMHz"]==2 || c["spiMHz"]==4) &&
        evaluate(c)=="VERIFIED" && c["sha256"]==digest(QByteArray::fromHex(str(c,"signatureHex").toLatin1())),
        "Неполные или противоречивые доказательства квалификации");
    slug(str(c,"id"));
    for (auto k:{"supplier","lot","board","marking"}) field(c,k);
}
void checkStandard(const QJsonObject &report,const QJsonObject &cycle,const QJsonObject &ref) {
    require(report["simulation"]==false && report["released"]==false &&
            report["profile"]=="standard" && (report["format"]=="esp-rc-otk/2" || report["format"]=="esp-rc-otk/3") &&
            report["serial"]==cycle["serial"] && report["chip"]==cycle["chip"] &&
            report["firmware"]==cycle["firmware"] && report["versionReg"]=="82" &&
            report["CL.restored"]==true && report["NT.restored"]==true &&
            (report["result"]=="REVIEW" || report["result"]=="PILOT"),
            "Нужен пилотный Standard этого экземпляра");
    auto fixture=report["plan"].toObject()["fixture"].toObject();
    require(fixture["classicMm"].toDouble()>0 && fixture["ntagMm"].toDouble()>0 &&
            !str(fixture,"fixtureId").isEmpty(),"Не подтверждены контрольные дистанции");
    auto expected=planRows("standard",report["format"]=="esp-rc-otk/2",cycle["firmware"]!="0.9.0"),steps=report["steps"].toArray();
    require(expected.size()==steps.size(),"Неполный Standard");
    for (int i=0;i<steps.size();i++) {
        auto row=steps[i].toObject();
        require(row["stepId"]==expected[i].toObject().value("stepId"),"Изменён план Standard");
        if (row["stepId"]=="RC.SELF")
            require(row["sdkVerdict"]=="UNKNOWN" && row["signatureHash"]==ref["sha256"] &&
                    (row["status"]=="REVIEW" || row["status"]=="PASS"),"Другая сигнатура Standard");
        else if (!expected[i].toObject()["required"].toBool(true))
            require(row["status"]=="SKIP" && !str(row,"reason").isEmpty(),"Нет причины пропуска");
        else require(row["status"]=="PASS","Остальные шаги Standard должны пройти");
    }
}
}
Registry::Registry(bool simulation,QString base) : sim(simulation) {
    if (base.isEmpty()) base=InspectionRunner::dataPath();
    root=base+(sim ? "/simulation":"");
    dir=root+"/references";
    require(QDir().mkpath(dir),"Недоступен реестр эталонов");
}
QString Registry::path(QString id) const {return dir+"/ref-"+slug(id)+".json";}
QStringList Registry::ids() const {
    QStringList result;
    for (auto f:QDir(dir).entryList({"ref-*.json"},QDir::Files,QDir::Name))
        result<<f.mid(4,f.size()-9);
    return result;
}
QJsonObject Registry::read(QString id) const {
    auto c=loadObject(path(id));
    require(c["simulation"]==sim && c["id"]==id && c["format"]=="esp-rc-reference/1",
            "Повреждена запись эталона");
    return c;
}
QJsonObject Registry::collect(const QJsonObject &params,QString port,QString reportPath,bool cold) {
    auto id=slug(str(params,"id"));
    auto module=field(params,"module");
    auto engineer=field(params,"operator");
    require(sim ? port.isEmpty() : InspectionRunner::validPort(port),"Выберите порт только для физического ридера");
    QLockFile lock(root+"/station.lock");
    require(lock.tryLock(),"Станция занята");
    require(!QFile::exists(root+"/pending.json"),"Сначала завершите восстановление метки");
    QJsonObject c;
    if (QFile::exists(path(id))) c=read(id);
    else {
        c={{"format","esp-rc-reference/1"},{"id",id},{"revision",params["revision"].toInt(1)},
           {"simulation",sim},{"method","MFRC522-SELF-1"},{"versionReg","82"},{"firmware","0.16.0"},
           {"created",stamp()},{"state","DRAFT"},{"cycles",QJsonArray{}}};
        require(c["revision"].toInt()>0,"Неверная версия эталона");
        for (auto k:{"supplier","lot","board","marking"}) c[k]=str(params,k).trimmed();
    }
    require(c["state"]=="DRAFT" || c["state"]=="FROZEN","Серия закрыта. Используйте новый ID");
    for (auto k:{"supplier","lot","board","marking"}) {
        if (cold) field(params,k);
        require(str(c,k)==str(params,k).trimmed(),"Не совпадает группа комплектующих");
    }
    require(c["revision"]==params["revision"].toInt(1),"Неверная версия эталона");
    auto cycles=c["cycles"].toArray();
    require(evaluate(c)==c["state"].toString(),"Нарушена история серий");
    rfid::Reader r(sim ? "sim://lab82" : port.toUtf8().constData());
    auto info=r.info();
    require(bool(info.simulated)==sim && info.protocol==1 && !info.major && info.minor==16 && c["firmware"]=="0.16.0" && !info.patch &&
            r.board().id==1,"Нужен D1 mini и кандидат для Firmware 0.16.0");
    if (sim) r.simulateTag(0);
    auto np=r.configStatus();
    require(!np.flags && (sim || (np.valid_mask&1)),"Проверьте паспорт и NPART");
    auto factory=r.factory();
    auto cfg=r.config();
    auto serial=sim ? "SIM-"+module:QString::fromLatin1(factory.identity.serial);
    auto chip=sim ? "SIM-"+module:QString::number(r.chip().id,16).toUpper();
    require(!serial.isEmpty() && chip!="0","Неизвестный экземпляр");
    require(!c.contains("spiMHz") || c["spiMHz"]==cfg.spi_mhz,"Изменилась частота SPI");
    c["spiMHz"]=cfg.spi_mhz;
    int previous=0;
    QSet<QString> modules;
    for (auto item:cycles) {
        auto a=item.toObject();
        modules.insert(str(a,"module"));
        if (a["module"]==module) {
            require(a["serial"]==serial && a["chip"]==chip,"Сменился ридер модуля");
            ++previous;
        } else require(a["serial"]!=serial && a["chip"]!=chip,"Повторный учёт ридера");
    }
    require(previous<3 && (previous || modules.size()<(cycles.size()<9 ? 3 : 5)),"Группа заполнена");
    QJsonObject cycle{{"id",uuid()},{"module",module},{"operator",engineer},{"serial",serial},{"chip",chip},
        {"cycle",cold ? previous+1 : 0},{"sdkBuild",RFID_SDK_BUILD},
        {"started",stamp()},{"versionReg","82"},{"simulation",sim},{"powerConfirmed",cold},
        {"port",port},{"firmware","0.16.0"},{"spiMHz",cfg.spi_mhz},{"app",FLASHER_VERSION},{"ok",false}};
    if (cold && previous==2) {
        if (sim) cycle["standardRun"]="SIM-"+module;
        else {
            auto report=loadObject(reportPath);
            checkStandard(report,cycle,c);
            cycle["standardRun"]=field(report,"id");
            cycle["reportHash"]=digest(compact(report));
        }
    }
    // A cold start is an operator attestation, never inferred from a reset or a new connection.
    const auto evidencePath=dir+"/series-"+str(cycle,"id")+".json";
    QJsonArray samples;
    auto record=[&] {
        cycle["samples"]=samples;
        save(evidencePath,cycle);
    };
    bool active=false;
    try {
        try { r.scan(); throw std::runtime_error("Снимите карту перед Self-Test"); }
        catch (const rfid::Error &e) {if (e.code!=RFID_NO_CARD) throw;}
        r.labBegin(); active=true;
        require(r.reg(0x37)==0x82,"Реестр 0x82 не заменяет эталоны NXP");
        record();
        for (int i=0;i<10;i++) {
            auto result=r.selfTest();
            QByteArray bytes(reinterpret_cast<const char*>(result.signature),64);
            QString signature=QString::fromLatin1(bytes.toHex());
            auto status=result.verdict==RFID_TEST_UNKNOWN ? "UNKNOWN" :
                        result.verdict==RFID_TEST_UNSTABLE ? "UNSTABLE":"UNEXPECTED";
            samples.append(QJsonObject{{"time",stamp()},{"versionReg",QString::number(result.version,16)},
                {"signatureHex",signature},{"sdkVerdict",status},{"sha256",digest(bytes)}});
            record();
            if (!c.contains("signatureHex")) {
                c["signatureHex"]=signature;
                c["sha256"]=digest(bytes);
            }
            require(result.version==0x82 && result.verdict==RFID_TEST_UNKNOWN &&
                    validSignature(signature) && c["signatureHex"]==signature && r.reg(0x37)==0x82,
                    "Расхождение Self-Test. Требуется расследование");
        }
        r.labEnd(); active=false;
        require(r.reset()==0x82 && np.generation==r.configStatus().generation &&
                !r.configStatus().flags,"Не подтверждено восстановление профиля");
        cycle["ok"]=true;
    } catch (const std::exception &e) {
        if (active) {try {r.labEnd();} catch (...) {}}
        cycle["error"]=QString::fromUtf8(e.what());
        record();
        if (!samples.isEmpty() || (active && cold && QFile::exists(path(id)))) {
            c["state"]="INVESTIGATION";
            c["failure"]=cycle;
            save(path(id),c);
        }
        throw;
    }
    cycle["finished"]=stamp();
    record();
    if (cold) cycles.append(cycle);
    else c["preview"]=cycle;
    c["cycles"]=cycles;
    c["state"]=evaluate(c);
    c["updated"]=stamp();
    save(path(id),c);
    require(read(id)==c,"Проверка реестра после записи не прошла");
    return c;
}

QByteArray Registry::trustedKey() const {
    QString text;
    if (sim) {
        QFile f(dir+"/simulation-public.hex");
        if (f.open(QIODevice::ReadOnly)) text=QString::fromLatin1(f.read(256)).trimmed();
    } else {
#ifdef Q_OS_WIN
        QSettings machine("HKEY_LOCAL_MACHINE\\SOFTWARE\\ESP-RC\\Flasher",QSettings::Registry64Format);
        text=machine.value("ReferencePublicKey").toString();
#endif
    }
    require(QRegularExpression("^[0-9a-fA-F]{128}$").match(text).hasMatch(),"Не задан доверенный открытый ключ P-256");
    return QByteArray::fromHex(text.toLatin1());
}

static QJsonObject verifyDecision(const QByteArray &pub,const QByteArray &payload,const QByteArray &sig,bool sim) {
    require(verifySignature(pub,payload,sig),"Недействительная подпись решения");
    auto body=QJsonDocument::fromJson(payload).object();
    require(body["format"]=="esp-rc-decision/1" && body["simulation"]==sim,"Несовместимый пакет решения");
    field(body,"reviewer"); field(body,"reason");
    auto ref=body["reference"].toObject();
    validateEvidence(ref,sim);
    require(ref["state"]=="VERIFIED" && body["referenceHash"]==digest(compact(ref)),"Изменены данные квалификации");
    auto state=str(body,"state");
    require(state=="APPROVED" || state=="SUSPENDED" || state=="REVOKED","Неизвестный статус решения");
    require(QDate::fromString(str(body,"until"),Qt::ISODate).isValid(),"Неверный срок действия");
    return body;
}

QJsonObject Registry::decision(QString id) const {
    auto c=read(id);
    auto events=c["decisions"].toArray();
    if (events.isEmpty()) {
        require(c["state"]!="APPROVED" && c["state"]!="SUSPENDED" && c["state"]!="REVOKED",
                "Подпись отсутствует");
        return {};
    }
    auto pub=trustedKey();
    c.remove("decisions");
    c["state"]="VERIFIED";
    QJsonObject last;
    QString previous;
    for (auto v:events) {
        auto event=v.toObject();
        auto raw=QByteArray::fromBase64(str(event,"payload").toLatin1());
        auto sig=QByteArray::fromBase64(str(event,"signature").toLatin1());
        auto body=verifyDecision(pub,raw,sig,sim);
        require(body["reference"].toObject()==c && str(body,"previous")==previous &&
                (previous.isEmpty() ? body["state"]=="APPROVED" :
                 last["state"]=="APPROVED" ? body["state"]!="APPROVED" :
                 last["state"]=="SUSPENDED" && body["state"]=="REVOKED"),"Неверная история решений");
        previous=digest(raw);
        last=body;
    }
    require(last["state"]==read(id)["state"],"Повреждён статус решения");
    last["digest"]=previous;
    last["keyId"]=digest(pub);
    return last;
}
void Registry::request(QString id,QString state,QString reviewer,QString reason,QDate until,QString destination) const {
    auto c=read(id);
    auto last=decision(id);
    require((state=="APPROVED" && c["state"]=="VERIFIED") ||
            (state=="SUSPENDED" && c["state"]=="APPROVED") ||
            (state=="REVOKED" && (c["state"]=="APPROVED" || c["state"]=="SUSPENDED")),
            "Переход запрещён. Для утверждения нужны три образца и два контрольных");
    c.remove("decisions");
    c["state"]="VERIFIED";
    validateEvidence(c,sim);
    require(until.isValid() && until>=QDate::currentDate(),"Проверьте срок действия");
    QJsonObject body{{"format","esp-rc-decision/1"},{"simulation",sim},{"reference",c},
        {"referenceHash",digest(compact(c))},{"previous",str(last,"digest")},{"state",state},
        {"reviewer",reviewer.trimmed()},{"reason",reason.trimmed()},{"created",stamp()},
        {"until",until.toString(Qt::ISODate)}};
    field(body,"reviewer"); field(body,"reason");
    require(!destination.isEmpty() && !QFile::exists(destination),"Укажите новый файл решения");
    auto bytes=compact(body);
    QFile file(destination);
    require(file.open(QIODevice::WriteOnly|QIODevice::NewOnly) && file.write(bytes)==bytes.size() &&
            file.flush(),"Ошибка экспорта решения");
}

QString Registry::install(QString pathToPackage) {
    QLockFile lock(root+"/station.lock");
    require(lock.tryLock(),"Станция занята");
    QFile bodyFile(pathToPackage),sigFile(pathToPackage+".sig");
    require(bodyFile.open(QIODevice::ReadOnly) && bodyFile.size()<256*1024 &&
            sigFile.open(QIODevice::ReadOnly) && sigFile.size()==64,"Нужны JSON и файл .sig (64 байта)");
    auto bytes=bodyFile.readAll(),signature=sigFile.readAll();
    auto body=verifyDecision(trustedKey(),bytes,signature,sim);
    auto ref=body["reference"].toObject();
    QString id=str(ref,"id");
    QJsonArray history;
    QString previous;
    if (QFile::exists(path(id))) {
        auto local=read(id);
        auto last=decision(id);
        if (!last.isEmpty()) {
            history=local["decisions"].toArray();
            previous=str(last,"digest");
            require(last["state"]!="REVOKED" && body["state"]!="APPROVED" &&
                    (last["state"]=="APPROVED" || body["state"]=="REVOKED"),"Решение уже закрыто");
            local.remove("decisions");
            local["state"]="VERIFIED";
        }
        require(ref==local,"Конфликт ID или данных эталона");
    }
    require(str(body,"previous")==previous && (previous.isEmpty()==(body["state"]=="APPROVED")),
            "Повтор или пропуск решения");
    if (body["state"]=="APPROVED")
        require(QDate::fromString(str(body,"until"),Qt::ISODate)>=QDate::currentDate(),"Истёк срок решения");
    history.append(QJsonObject{{"payload",QString::fromLatin1(bytes.toBase64())},
                               {"signature",QString::fromLatin1(signature.toBase64())}});
    ref["decisions"]=history;
    ref["state"]=body["state"];
    save(path(id),ref);
    require(decision(id)["digest"]==digest(bytes),"Не подтверждён импорт");
    return id;
}

QJsonObject Registry::evaluate82(const QJsonObject &fixture,QString actual,int spi,QString firmware) const {
    QJsonObject result{{"referenceSource","INTERNAL"},{"actualHash",actual},{"referenceState","MISSING"},
                       {"match",false},{"decision","REVIEW"}};
    auto id=str(fixture,"referenceId");
    if (id.isEmpty()) {result["reason"]="Нет утверждённого эталона";return result;}
    result["referenceId"]=id;
    try {
        auto c=read(id);
        result["referenceVersion"]=c["revision"];
        result["expectedHash"]=c["sha256"];
        result["referenceState"]=c["state"];
        auto body=decision(id);
        if (body.isEmpty() || body["state"]!="APPROVED") {
            result["reason"]="Эталон не действует · "+str(c,"state");
            return result;
        }
        result["keyId"]=body["keyId"];
        result["decisionHash"]=body["digest"];
        if (QDate::fromString(str(body,"until"),Qt::ISODate)<QDate::currentDate()) {
            result["referenceState"]="EXPIRED";
            result["reason"]="Срок действия истёк";
            return result;
        }
        bool applicable=c["firmware"]==firmware && fixture["referenceVersion"]==c["revision"] && c["spiMHz"]==spi;
        for (auto key:{"supplier","lot","board","marking"}) applicable&=fixture.value(key)==c.value(key);
        if (!applicable) {result["reason"]="Не совпадают группа, версия, FW или SPI";return result;}
        if (c["sha256"]!=actual) {result["reason"]="Сигнатура отличается от эталона";return result;}
        result["match"]=true;
        result["decision"]="PASS";
        result["reason"]="Совпадение · "+id+" v"+QString::number(c["revision"].toInt());
    } catch (const std::exception &e) {
        result["referenceState"]="UNTRUSTED";
        result["reason"]=QString::fromUtf8(e.what());
    }
    return result;
}
}
