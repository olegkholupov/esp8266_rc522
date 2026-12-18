#include "protocol.h"
#include "registry.h"
#include "reference.h"
#include <QCoreApplication>
#include <QSysInfo>
#include <cstring>
using namespace otk;

namespace {
struct Finding {
    QString reason,state="INCOMPLETE",source="station";
};
void check(bool ok,QString reason,QString state="INCOMPLETE",QString source="station") {
    if (!ok) throw Finding{reason,state,source};
}
struct RunStore {
    QString dir;
    QString current() const {return dir+"/current.json";}
    void persist(const QJsonObject &r) {
        save(current(),r);
        require(loadObject(current())==r,"Не подтверждена запись протокола");
    }
    void close(const QJsonObject &r) {
        persist(r);
        require(QFile::rename(current(),dir+"/report.json"),"Не удалось зафиксировать отчёт");
    }
};
template<class T> bool equalBytes(const T &a,const T &b) {return !std::memcmp(&a,&b,sizeof(T));}
QString hex(unsigned n) {return QString::number(n,16).toUpper();}
}

int InspectionRunner::accept(const QString &port) {
    const bool sim=settings.simulation,quick=settings.profile=="quick",extended=settings.profile=="extended";
    const QString station=sim ? settings.root : dataPath();
    const QString journal=station+"/pending.json";
    const QString id=QUuid::createUuid().toString(QUuid::WithoutBraces);
    const QString base=settings.root+"/runs";
    QDir history(base);
    // Finalize interrupted attempts without ever replaying a tag write.
    for (auto folder:history.entryList(QDir::Dirs|QDir::NoDotAndDotDot)) {
        RunStore prev{history.filePath(folder)};
        if (!QFile::exists(prev.current())) continue;
        auto old=loadObject(prev.current());
        require(old["id"]==folder && (old["format"]=="esp-rc-otk/2" || old["format"]=="esp-rc-otk/3"),"Неизвестный незакрытый протокол");
        auto rows=old["steps"].toArray();
        for (int i=0;i<rows.size();++i) {
            auto row=rows[i].toObject();
            if (row["status"]=="WAIT" || row["status"]=="RUN" || row["status"]=="ACTION") {
                row["status"]="INCOMPLETE"; row["description"]="Прервано завершением программы"; rows[i]=row;
            }
        }
        old["steps"]=rows; old["result"]="INCOMPLETE"; old["released"]=false;
        old["conclusion"]="НЕ ЗАВЕРШЕНО"; old["finished"]=stamp();
        prev.close(old);
        writePdf(prev.dir+"/report.pdf",old);
    }
    RunStore store{base+"/"+id};
    require(QDir().mkpath(store.dir),"Недоступен каталог прогона");
    auto rows=planRows(settings.profile);
    QElapsedTimer clock,stepTime;
    clock.start();
    QJsonObject report{{"format","esp-rc-otk/3"},{"id",id},{"started",stamp()},{"profile",settings.profile},
        {"station",QSysInfo::machineHostName()},{"operator",settings.operatorName},{"simulation",sim},
        {"app",FLASHER_VERSION},{"sdk",RFID_SDK_BUILD},{"port",port},{"released",false},{"result","RUN"},
        {"utcOffset",QDateTime::currentDateTime().offsetFromUtc()}};
    QJsonObject plan{{"version",3},{"rows",rows},{"profile",settings.profile},
        {"classic",settings.classic},{"ntag",settings.ntag},{"timeoutMs",60000}};
    int index=-1;
    QString active,reason;
    QString controlDecision;
    bool recovery=QFile::exists(journal),critical=false,qualified=false;
    QJsonObject fixture;
    bool decodingTrace=false;
    auto publish=[&] {
        // The entire trace arrives atomically. Persist once before and once after decoding it.
        if (decodingTrace) return;
        report["steps"]=rows;
        report["durationMs"]=double(clock.elapsed());
        store.persist(report);
        emit updated(report);
    };
    auto finish=[&](QString text,QString status="PASS",QString source="device",int sdk=0) {
        auto row=rows[index].toObject();
        row["status"]=status; row["source"]=source; row["description"]=text;
        row["reason"]=status=="PASS"?QString{}:text;
        row["actual"]=text; row["sdkCode"]=sdk; row["finished"]=stamp();
        row["durationMs"]=row.contains("rfMs") ? row["rfMs"].toDouble() : double(stepTime.elapsed());
        rows[index]=row;
        active.clear();
        publish();
        emit progress(index,status,row["title"].toString()+" | "+text);
    };
    auto start=[&](QString key,QString message={}) {
        if (!critical) check(!cancelled,"Остановлено оператором","INCOMPLETE","operator");
        int next=index+1;
        while (next<rows.size() && rows[next].toObject()["stepId"]!=key) ++next;
        require(next<rows.size(),"Нарушена последовательность плана ОТК");
        index=next; active=key;
        auto row=rows[index].toObject();
        row["started"]=stamp(); row["attempts"]=1;
        row["status"]=message.isEmpty() ? "RUN" : "ACTION";
        if (!message.isEmpty()) row["description"]=message;
        rows[index]=row;
        stepTime.restart();
        publish();
        if (!message.isEmpty()) emit progress(index,"WAIT",message);
    };
    auto metric=[&](QString key,QJsonValue value) {
        auto row=rows[index].toObject(); row[key]=value; rows[index]=row;
    };
    auto ask=[&](QString text) {
        if (sim) return true;
        emit progress(index,"WAIT",text);
        return settings.confirm && settings.confirm(text);
    };
    auto failed=[&](const Finding &f,int sdk=0) {
        decodingTrace=false;
        reason=f.reason;
        report["failure"]=QJsonObject{{"source",f.source},{"reason",reason},{"sdkCode",sdk},{"status",f.state}};
        if (!active.isEmpty()) finish(reason,f.state,f.source,sdk);
    };
    emit progress(0,"START",port);
    publish();
    try {
        if (!settings.stationFile.isEmpty() && !sim) fixture=loadObject(settings.stationFile);
        // Persist only inspection parameters. Station files may also contain credentials.
        QJsonObject publicFixture;
        for (auto k:{"approved","fixtureId","classic","ntag","classicHash","ntagHash","classicMm","ntagMm",
                     "referenceId","referenceVersion","supplier","lot","board","marking","edgeMm",
                     "controlRun","controlSerial","station","date","configHash","ledMask"}) {
            auto v=fixture.value(k);
            if (v.isString() || v.isDouble() || v.isBool()) publicFixture[k]=v;
        }
        for (auto family:{"Ultralight","NTAG213","NTAG215"}) {
            if (!fixture.contains(family)) continue;
            auto ref=fixture[family].toObject();
            publicFixture[family]=QJsonObject{{"uid",ref["uid"].toString()},{"sha256",ref["sha256"].toString()}};
        }
        for (int i=0;i<rows.size();++i) {
            auto row=rows[i].toObject();
            auto group=row["group"].toString();
            if (!sim && (group=="Ultralight" || group=="NTAG213" || group=="NTAG215") && !fixture.contains(group)) {
                row["required"]=false;
                rows[i]=row;
            }
        }
        plan["rows"]=rows;
        plan["fixture"]=publicFixture;
        report["plan"]=plan;
        report["planSha256"]=digest(QJsonDocument(plan).toJson(QJsonDocument::Compact));
        auto validHash=[&](QString key) {
            return QRegularExpression("^[0-9a-f]{64}$").match(fixture[key].toString()).hasMatch();
        };
        bool calibrated=fixture["approved"].toBool() && !fixture["fixtureId"].toString().isEmpty()
            && !fixture["controlRun"].toString().isEmpty() && fixture["date"]==QDate::currentDate().toString(Qt::ISODate)
            && fixture["station"]==report["station"] && !settings.operatorName.trimmed().isEmpty()
            && fixture["classicMm"].toDouble()>0 && fixture["ntagMm"].toDouble()>0
            && (!extended || fixture["edgeMm"].toDouble()>0);
        if (!sim && !quick && !recovery) {
            check(validHash("classicHash") && validHash("ntagHash"),"Укажите хеши обоих эталонов в профиле стенда");
            check(settings.classic==fixture["classic"] && settings.ntag==fixture["ntag"],
                  "UID не соответствуют профилю стенда");
        }
        if (fixture["approved"].toBool() && !sim && !quick && !recovery) {
            auto controlId=fixture["controlRun"].toString();
            check(calibrated && QUuid(controlId).toString(QUuid::WithoutBraces)==controlId &&
                  !QUuid(controlId).isNull(),"Нет действующей проверки станции");
            auto control=loadObject(history.filePath(controlId+"/report.json"));
            for (auto value:control["steps"].toArray()) {
                auto row=value.toObject();
                if (row["stepId"]=="RC.SELF" && row["status"]=="PASS")
                    controlDecision=row["decisionHash"].toString();
            }
            auto controlFixture=control["plan"].toObject()["fixture"].toObject();
            check(control["format"]=="esp-rc-otk/3" && control["firmware"]=="0.16.0" && control["id"]==controlId &&
                  control["simulation"]==false && control["station"]==report["station"] &&
                  control["serial"]==fixture["controlSerial"] && !control["serial"].toString().isEmpty() &&
                  control["profile"]=="standard" && control["result"]=="PILOT" &&
                  control["CL.restored"].toBool() && control["NT.restored"].toBool() &&
                  QDateTime::fromString(control["finished"].toString(),Qt::ISODateWithMs).toLocalTime().date()==QDate::currentDate(),
                  "Не подтверждён контрольный прогон станции");
            for (auto k:{"fixtureId","classic","ntag","classicHash","ntagHash","classicMm","ntagMm","referenceId","referenceVersion","supplier","lot","board","marking"})
                check(controlFixture.value(k)==fixture.value(k),"Изменились эталоны или параметры стенда");
        }
        qualified=!sim && !quick && calibrated && validHash("classicHash") && validHash("ntagHash");
        report["qualifiedStation"]=qualified;
        if (recovery) {
            auto previous=loadObject(journal);
            check(!quick && previous["classic"].isBool(),"Для восстановления выберите Standard и укажите эталон");
            report["recoveryOf"]=previous["run"];
        }
        start("ESP.ID");
        auto device=std::make_unique<rfid::Reader>(port.toUtf8().constData());
        auto &r=*device;
        r.ping();
        auto info=r.info();
        auto chip=r.chip().id;
        report["chip"]=hex(chip);
        report["firmware"]=QString("%1.%2.%3").arg(info.major).arg(info.minor).arg(info.patch);
        check(bool(info.simulated)==sim && info.protocol==1 && r.board().id==1 &&
              (sim || chip) && (report["firmware"]=="0.16.0" || (!qualified && report["firmware"]=="0.12.1") || (!qualified && (info.minor==9 || info.minor==10 || info.minor==11 || info.minor==12 || info.minor==13 || info.minor==14 || info.minor==15) && !info.major && !info.patch)),"Нужна FW 0.16.0 для допуска","REVIEW");
        if (info.minor==9 && !quick) {
            // Keep the 0.9 pilot path, including recovery of pending test writes.
            for (int i=0;i<rows.size();++i) {
                auto row=rows[i].toObject();
                if (row["layer"]=="ISO 14443-A" && row["phase"]!="SCAN") {
                    row["required"]=false;
                    rows[i]=row;
                }
            }
            auto planned=rows;
            planned[0]=plan["rows"].toArray().first().toObject();
            plan["rows"]=planned;
            report["plan"]=plan;
            report["planSha256"]=digest(QJsonDocument(plan).toJson(QJsonDocument::Compact));
        }
        if (sim) {
            r.provision(0,{"SIM-0001","ESP-RC D1 mini","1","SIM","2026-12-18"});
            r.saveConfig();
        }
        finish("ESP "+hex(chip)+" · D1 mini · FW "+report["firmware"].toString());
        start("ESP.FLASH");
        auto flash=r.flash();
        report["flashId"]=hex(flash.id);
        check(flash.map==4 && flash.megabytes==4 && (sim || ((flash.id>>16)&255)==22),"Проверьте Flash и карту разделов","REVIEW");
        finish("4 МиБ · карта 4");
        start("ESP.PASSPORT");
        auto factory=r.factory();
        auto np=r.configStatus();
        check(np.valid_mask&1,"Нет действительного заводского паспорта","REVIEW");
        QString serial=factory.identity.serial;
        report["serial"]=serial; report["batch"]=factory.identity.batch;
        report["model"]=factory.identity.model; report["revision"]=factory.identity.revision;
        check(report["model"]=="ESP-RC D1 mini" && report["revision"]=="1" && !serial.isEmpty() &&
              !report["batch"].toString().isEmpty() && QString(factory.profile)=="default","Несовместимый паспорт","REVIEW");
        if (qualified) check(serial!=fixture["controlSerial"],"Контрольный ридер нельзя выпускать по собственной проверке");
        for (auto folder:history.entryList(QDir::Dirs|QDir::NoDotAndDotDot,QDir::Time)) {
            auto path=history.filePath(folder+"/report.json");
            if (!QFile::exists(path)) continue;
            auto prev=loadObject(path);
            if (!prev.contains("serial")) continue;
            bool sameSerial=prev["serial"]==serial,sameChip=prev["chip"]==report["chip"];
            check(sameSerial==sameChip,"Конфликт серийного номера и Chip ID","REVIEW");
            if (sameSerial && !report.contains("previousRun")) report["previousRun"]=prev["id"];
        }
        finish(serial+" · рев. 1 · "+report["batch"].toString());
        start("ESP.NPART");
        auto cfg=r.config();
        auto mask=r.led().first;
        check(np.schema==1 && np.slot>=1 && np.slot<=2 && (np.valid_mask&(1<<np.slot)) && !np.flags,
              "NPART не готов к испытаниям","REVIEW");
        report["generation"]=double(np.generation); report["ledMask"]=mask;
        QByteArray settingsBytes(reinterpret_cast<const char*>(&cfg),sizeof cfg);
        rfid_poll_v1 polling{};
        if (info.minor>=11) {
            polling=r.polling();
            settingsBytes.append(reinterpret_cast<const char*>(&polling),sizeof polling);
            report["pollMs"]=polling.interval_10ms*10;
            report["insertCount"]=polling.insert_count;
            report["removeCount"]=polling.remove_count;
        }
        report["configHash"]=digest(settingsBytes);
        if (qualified) check(fixture["configHash"]==report["configHash"] && fixture["ledMask"]==mask,
                             "Конфигурация расходится с профилем","REVIEW");
        finish(QString("Слот %1 · поколение %2 · LED %3").arg(np.slot==1?"A":"B").arg(np.generation).arg(mask));
        start("ESP.GPIO");
        auto p=r.hardware();
        check(p.cs==4 && p.reset==16 && p.irq==5 && p.sck==14 && p.miso==12 && p.mosi==13 &&
              p.led==2 && cfg.cs==4 && cfg.reset==16 && cfg.irq==5,"Неверная распиновка","REVIEW");
        finish("CS 4 · RST 16 · IRQ 5 · SPI 14/12/13 · LED 2");
        start("ESP.USB");
        QList<qint64> times;
        for (int i=0;i<50;++i) {
            QElapsedTimer timer; timer.start(); r.ping(); times<<timer.nsecsElapsed()/1000;
        }
        std::sort(times.begin(),times.end());
        metric("attempts",50); metric("unit","us"); metric("p95",double(times[47]));
        finish(QString("50/50 · медиана %1 · p95 %2 · макс. %3 мкс").arg(times[24]).arg(times[47]).arg(times.last()));
        if (!quick && !recovery) {
            start("ESP.LED","Наблюдайте за синим D4 в течение 7 секунд");
            int edges=0;
            try {
                if (!(mask&1)) r.applyConfig(cfg,mask|1);
                bool last=false;
                QElapsedTimer t; t.start();
                for (int i=0;!cancelled && edges<2 && (sim ? i<7100 : t.elapsed()<7000);++i) {
                    bool on=r.led().second;
                    if (on && !last) edges++;
                    last=on;
                    if (!sim) QThread::msleep(5);
                }
            } catch (...) {if (!(mask&1)) r.reloadConfig(); throw;}
            if (!(mask&1)) r.reloadConfig();
            check(edges>=2,"Нет двух импульсов GPIO2","REVIEW","device");
            bool seen=ask("Подтвердите две видимые вспышки синего LED D4");
            finish(seen ? "GPIO2 и видимая индикация подтверждены" : "GPIO2 исправен · нет визуального подтверждения",
                   seen ? "PASS":"REVIEW","operator");
        }
        uint8_t version=0;
        if (!recovery) {
            start("RC.RESET");
            version=r.reset();
            report["versionReg"]=hex(version);
            check(version==0x82 || version==0x91 || version==0x92,"Неизвестный VersionReg","REVIEW");
            auto deviceCheck=[&](bool ok,QString what) {
                check(ok,what,calibrated ? "FAIL":"REVIEW","device");
            };
            deviceCheck(r.reset()==version && r.reset()==version,"Нестабильный VersionReg");
            finish("VersionReg 0x"+hex(version)+" · 3/3");
            r.labBegin();
            for (int mhz:{1,2,4,8}) if (extended || mhz!=8) {
                start("RC.SPI"+QString::number(mhz));
                auto stats=r.spiTest(mhz,extended ? 10000 : 1024);
                metric("attempts",int(stats.samples)); metric("errors",int(stats.errors));
                deviceCheck(!stats.errors,"Ошибки SPI · "+QString::number(stats.errors));
                finish(QString("%1 чтений · 0 ошибок").arg(stats.samples));
            }
            start("RC.FIFO");
            std::array<uint8_t,64> data{},out{};
            for (unsigned i=0;i<64;i++) data[i]=i*37;
            r.fifoWrite(data.data(),64); r.fifoRead(out.data(),64);
            deviceCheck(data==out && r.reg(10)==0,"FIFO не совпал");
            finish("64/64 байта · FIFO пуст");
            start("RC.CRC");
            uint8_t bytes[]={0x30,4};
            deviceCheck(r.crcA(bytes,2)==0xee26,"Ошибка CRC-A");
            finish("30 04 → EE26");
            start("RC.SELF");
            auto self=r.selfTest();
            auto hash=digest(QByteArray(reinterpret_cast<const char*>(self.signature),64));
            metric("signatureHash",hash);
            metric("attempts",2);
            metric("sdkVerdict",self.verdict==RFID_TEST_UNKNOWN ? "UNKNOWN" :
                   self.verdict==RFID_TEST_PASS ? "PASS" : self.verdict==RFID_TEST_UNSTABLE ? "UNSTABLE":"FAIL");
            deviceCheck(version==self.version && r.reg(0x37)==version,"Изменился VersionReg");
            deviceCheck(self.verdict==RFID_TEST_PASS || self.verdict==RFID_TEST_UNKNOWN,"Self-Test FAIL или UNSTABLE");
            if (self.verdict==RFID_TEST_PASS) {
                metric("referenceSource","NXP");
                metric("referenceState","VENDOR");
                metric("match",true);
                metric("decision","PASS");
                finish("Две сигнатуры совпали с эталоном NXP");
            } else {
                check(version==0x82,"Неизвестный VersionReg","REVIEW");
                auto evaluation=Registry(sim).evaluate82(fixture,hash,cfg.spi_mhz,report["firmware"].toString());
                if (qualified && evaluation["match"].toBool() &&
                    (controlDecision.isEmpty() || evaluation["decisionHash"]!=controlDecision)) {
                    evaluation["decision"]="REVIEW";
                    evaluation["reason"]="Повторите контрольный Standard с текущим решением";
                }
                for (auto it=evaluation.begin();it!=evaluation.end();++it) metric(it.key(),it.value());
                finish("UNKNOWN · "+evaluation["reason"].toString(),evaluation["decision"].toString());
            }
            if (!quick) {
                start("RC.TIMER");
                auto irq=[&](bool active) {
                    auto s=r.control();
                    deviceCheck(s.irq_active==int(active),"Проверьте линию IRQ GPIO5");
                };
                r.control(RFID_LAB_ENABLE,1,0); r.control(RFID_LAB_CLEAR,127,20);
                irq(false);
                auto expiry=[&](bool repeat) {
                    QElapsedTimer wait; wait.start();
                    for (int i=0;i<500 && wait.elapsed()<500;i++) {
                        auto s=r.control();
                        if ((s.com_irq&1) && s.irq_active==1 && bool(s.status&8)==repeat) return;
                    }
                    deviceCheck(false,"Нет ожидаемого TimerIRq за 500 мс");
                };
                r.control(RFID_LAB_START,1694,100); expiry(false);
                r.control(RFID_LAB_CLEAR,1,0); irq(false);
                // Leave enough time for USB between clearing the first edge and the next period.
                r.control(RFID_LAB_REPEAT,1694,400); expiry(true);
                deviceCheck(r.control(RFID_LAB_CLEAR,1,0).irq_active==0,"TimerIRq не сброшен");
                expiry(true);
                r.control(RFID_LAB_STOP); r.control(RFID_LAB_CLEAR,1,0); irq(false);
                finish("Один импульс и два периода · IRQ подтверждён");
                start("RC.IRQ");
                r.control(RFID_LAB_ENABLE,0,4); r.control(RFID_LAB_CLEAR,0,4); irq(false);
                r.crcA(bytes,2);
                deviceCheck(r.control().div_irq&4,"Нет CRCIRq"); irq(true);
                r.control(RFID_LAB_CLEAR,0,4); irq(false);
                finish("CRCIRq · HIGH → LOW → HIGH");
                start("RC.RF");
                deviceCheck(!(r.control(RFID_LAB_RF,0).tx&3) && (r.control(RFID_LAB_RF,1).tx&3)==3,"TxControlReg не совпал");
                finish("TxControlReg · TX1/TX2 00 → 11");
            }
            r.labEnd();
        }
        auto empty=[&](QString key) {
            start(key,"Уберите все метки с ридера");
            if (sim) r.simulateTag(0);
            QElapsedTimer wait; wait.start();
            int absent=0;
            while (absent<3) {
                check(!cancelled && wait.elapsed()<60000,"Тайм-аут снятия карты или отмена","INCOMPLETE","operator");
                try { r.scan(); absent=0; }
                catch (const rfid::Error &e) {
                    if (e.code!=RFID_NO_CARD) throw;
                    absent++;
                }
                if (!sim) QThread::msleep(150);
            }
            finish("3/3 · NO_CARD");
        };
        if (!quick && !recovery) empty("RC.EMPTY");
        auto skip=[&](QString key,QString why) {
            start(key);
            metric("attempts",0);
            require(!rows[index].toObject()["required"].toBool(true),"Обязательная команда не может быть пропущена");
            metric("evidence","none");
            finish(why,"SKIP","station");
        };
        auto activation=[&](QString prefix,rfid::Reader &reader,QString expected,bool classic) {
            start(prefix+"SCAN");
            auto card=reader.scan();
            auto atqa=unsigned(card.atqa[0]) | (unsigned(card.atqa[1])<<8);
            metric("atqa",int(atqa)); metric("sak",card.sak);
            metric("uidLength",card.length);
            metric("evidence","SDK Scan (aggregate)");
            check(uid(card)==expected && (card.length==7 || (classic && card.length==4)) &&
                  atqa==(card.length==7?0x44u:4u) && card.sak==(classic?8:0),
                  "Не совпали UID, ATQA или SAK","INCOMPLETE","reference");
            finish("ATQA 0x"+hex(atqa)+" · SAK 0x"+hex(card.sak)+" · UID "+expected+
                   (card.length==7?" · CL1+CL2":" · CL1")+" · суммарно");
            if (report["firmware"]=="0.9.0") {
                for (auto v:plan["rows"].toArray()) {
                    auto row=v.toObject();
                    if (row["layer"]=="ISO 14443-A" && row["phase"]!="SCAN" &&
                        row["stepId"].toString().startsWith(prefix))
                        skip(row["stepId"].toString(),"Требуется Firmware 0.10.0");
                }
                return;
            }
            start(prefix+"REQA");
            auto trace=reader.isoSession();
            decodingTrace=true;
            auto phase=[&](int slot,QString key) {
                if (slot) start(prefix+key);
                const auto &p=trace.phases[slot];
                metric("evidence","ISO_SESSION/1");
                metric("slot",slot+1);
                metric("rfMs",p.ms);
                if (trace.failed==slot+1) {
                    throw rfid::Error(trace.error);
                }
                check(p.observed==1,"Нет измерения "+key,"INCOMPLETE","device");
                return p;
            };
            for (int pass=0;pass<2;++pass) {
                if (pass) {
                    phase(7,"HLTA");
                    finish("TimerIRq · ответа нет");
                    phase(8,"QUIET");
                    finish("TimerIRq · нет ATQA в HALT");
                }
                int base=pass?9:0;
                QString op=pass?"WUPA":"REQA";
                auto response=phase(base,op);
                check(!std::memcmp(response.data,card.atqa,2),"Изменился ATQA","REVIEW","reference");
                finish("ATQA 0x"+hex(atqa)+" · 7 бит запроса");
                for (int level=0;level<(classic?1:2);++level) {
                    auto key=op+".CL"+QString::number(level+1);
                    bool more=!classic && level==0;
                    auto a=phase(base+1+2*level,key+".AC");
                    auto b=a.data;
                    check(!(b[0]^b[1]^b[2]^b[3]^b[4]) && (!more || b[0]==0x88) &&
                          !std::memcmp(b+more,card.uid+3*level,4-more),"UID или BCC изменился","REVIEW","reference");
                    metric("bcc",b[4]);
                    finish(QString(more?"CT 0x88 · ":"")+"UID совпал · BCC 0x"+hex(b[4]));
                    auto sel=phase(base+2+2*level,key+".SEL");
                    check(sel.data[0]==(more?4:card.sak),"Не совпал SAK","REVIEW","reference");
                    metric("sak",sel.data[0]);
                    finish("SAK 0x"+hex(sel.data[0])+" · CRC-A подтверждён");
                }
            }
            check(!trace.error,"Неожиданная фаза ISO-A","REVIEW","device");
            decodingTrace=false;
            publish();
        };
        auto type2=[&](QString prefix,rfid::Reader &reader,int pages) {
            bool legacy=pages==16;
            if (!legacy) {
                start(prefix+"VERSION");
                auto info=reader.type2Info();
                auto v=QByteArray(reinterpret_cast<const char*>(info.version),8).toHex();
                auto expected=pages==226?"0004040201001303":pages==40?"0004040201000f03":"0004040201001103";
                check(info.last_page==pages-1 && v==expected,"GET_VERSION не соответствует модели","INCOMPLETE","reference");
                finish(QString::fromLatin1(v.toUpper())+" · "+QString::number(pages)+" стр.");
            }
            start(prefix+"READ");
            if (legacy) check(reader.type2Info(true).last_page==15,"Неверный профиль Ultralight");
            auto data=reader.type2Read(0,pages);
            QByteArray bytes(reinterpret_cast<const char*>(data.data()),data.size());
            check(bytes.size()==4*pages,"Неполный READ");
            QString range="0x00–0x"+hex(pages-1);
            finish(range+" · "+QString::number(bytes.size())+" байт");
            if (!legacy) {
                start(prefix+"FAST");
                check(reader.type2Read(0,pages,true)==data,"FAST_READ расходится с READ","REVIEW","unknown");
                finish(range+" · полное совпадение с READ");
            }
            return bytes;
        };
        auto test=[&](bool classic) {
            const QString prefix=classic ? "CL." : "NT.";
            const QString name=classic ? "Classic 1K" : "NTAG216";
            const QString uidExpected=classic ? settings.classic : settings.ntag;
            auto hashKey=classic ? "classicHash":"ntagHash";
            if (!sim && !recovery) check(validHash(hashKey),"Нет SHA-256 зарегистрированного эталона "+name);
            start(prefix+"CARD",(recovery ? "Восстановление · " : "")+QString("Приложите %1 · %2").arg(name,uidExpected));
            if (sim) r.simulateTag(classic ? 1:2);
            ReferenceTag tag{r,classic,uidExpected};
            QElapsedTimer wait; wait.start();
            while (true) {
                check(!cancelled && wait.elapsed()<60000,"Не предъявлен эталон "+name,"INCOMPLETE","reference");
                try {
                    auto card=r.scan();
                    if (uid(card)==uidExpected) {if (recovery) tag.identify(card); break;}
                } catch (const rfid::Error &e) {
                    if (e.code!=RFID_NO_CARD && e.code!=RFID_CARD_TIMEOUT) throw;
                }
                QThread::msleep(150);
            }
            finish(name+" · UID совпал");
            QByteArray zero(tag.length(),0),pattern(tag.length(),char(0xa5));
            auto restore=[&] {
                auto rec=loadObject(journal);
                check(rec["classic"]==classic && rec["uid"]==uidExpected && rec["original"]==QString::fromLatin1(zero.toHex()),
                      "Не совпали данные журнала");
                auto current=tag.image();
                auto block=current.mid(tag.offset(),tag.length());
                current.replace(tag.offset(),tag.length(),zero);
                check((block==zero || block==pattern) && rec["sha256"]==digest(current),
                      "Эталон изменён извне, автоматическое восстановление запрещено");
                if (block==pattern) tag.write(zero);
                check(tag.image()==current,"Не подтверждено восстановление");
                if (!classic) tag.reader.readNdef();
                report[prefix+"restored"]=true;
            };
            auto closeJournal=[&] {
                finish("Исходный SHA-256 подтверждён");
                require(QFile::remove(journal),"Журнал не закрыт");
                critical=false;
            };
            if (recovery) {
                start(prefix+"RESTORE","Восстановление по журналу");
                restore(); closeJournal();
                throw Finding{"Эталон восстановлен. Начните новый полный прогон"};
            }
            auto series=[&](bool edge) {
                start(prefix+(edge?"EDGE":"SERIES"));
                if (calibrated || edge || fixture[classic?"classicMm":"ntagMm"].toDouble()>0) {
                    auto distance=fixture[edge?"edgeMm":classic?"classicMm":"ntagMm"].toDouble();
                    check((distance>0 || sim) && ask(QString("Установите %1 на расстоянии %2 мм").arg(name).arg(distance)),
                          "Позиция не подтверждена","INCOMPLETE","operator");
                }
                int n=extended ? 100:20;
                for (int i=0;i<n;++i) {
                    check(!cancelled,"Остановлено оператором");
                    metric("attempts",i+1);
                    tag.identify(r.scan());
                }
                finish(QString("%1/%1 · идентичность подтверждена").arg(n));
            };
            activation(prefix,r,uidExpected,classic);
            series(false);
            if (extended) {
                series(true);
                check(ask("Верните эталон в рабочую позицию"),"Не подтверждён возврат метки");
            }
            QByteArray before;
            if (classic) {
                for (int sector=0;sector<16;++sector) {
                    auto suffix="."+QString::number(sector);
                    int first=4*sector;
                    start("CL.AUTH"+suffix);
                    metric("sector",sector);
                    tag.identify(r.scan());
                    r.classicAuth(first,tag.key);
                    finish("Блок 0x"+hex(first)+" · доступ подтверждён");
                    start("CL.READ"+suffix);
                    metric("sector",sector);
                    for (int block=first;block<first+4;++block) {
                        metric("address",block);
                        metric("attempts",block-first+1);
                        auto b=r.classicRead(block);
                        before.append(reinterpret_cast<const char*>(b.data()),16);
                    }
                    finish("0x"+hex(first)+"–0x"+hex(first+3)+" · 4/4 блока");
                }
            } else before=type2(prefix,r,226);
            start(prefix+"IMAGE");
            auto hash=digest(before);
            metric("sha256",hash);
            check(sim || fixture[hashKey]==hash,"Не совпал зарегистрированный дамп","INCOMPLETE","reference");
            check(before.mid(tag.offset(),tag.length())==zero,"Область записи занята");
            if (classic) check(before.mid(118,3).toHex()=="ff0780","Права сектора 1 не соответствуют эталону");
            finish(classic ? "16 секторов · 64 блока прочитаны" : "226 страниц · READ и FAST_READ совпали");
            if (!classic) {
                start("NT.NDEF");
                auto n=r.readNdef();
                check(before.mid(12,4).toHex()=="e1106d00" && !(before[11]&0x40) &&
                      before[16]==3 && n.raw.size()<=37 && uint8_t(before[17])==n.raw.size() &&
                      uint8_t(before[18+n.raw.size()])==254,"Страница 14 не подтверждена как свободная");
                auto message=QByteArray(reinterpret_cast<const char*>(n.raw.data()),n.raw.size());
                check(before.mid(18,message.size())==message,"Содержимое NDEF отличается от дампа","REVIEW","unknown");
                metric("messageSha256",digest(message));
                finish(QString("CC и TLV · %1 байт совпали · 0x0E свободна").arg(n.raw.size()));
            }
            start(prefix+"WRITE","Не убирайте метку до подтверждения восстановления");
            check(tag.read()==zero && !cancelled,"Остановка или изменение метки");
            QJsonObject rec{{"uid",uidExpected},{"classic",classic},{"original",QString::fromLatin1(zero.toHex())},
                            {"pattern",QString::fromLatin1(pattern.toHex())},{"offset",tag.offset()},{"sha256",hash},{"run",id}};
            require(!QFile::exists(journal),"Не закрыт предыдущий журнал");
            save(journal,rec);
            require(loadObject(journal)==rec,"Журнал не подтверждён");
            critical=true;
            try {
                tag.write(pattern);
                finish(classic?"Блок 0x04 · A5":"Страница 0x0E · A5");
                start(prefix+"CHECK");
                auto expected=before;
                expected.replace(tag.offset(),tag.length(),pattern);
                check(tag.image()==expected,"Ошибка контрольной вычитки","REVIEW","unknown");
                finish("Подтверждена только тестовая область");
            } catch (...) {
                // Storage errors must not prevent a physical restore attempt.
                auto error=std::current_exception();
                restore();
                if (!active.isEmpty()) finish("Исход записи не подтверждён","INCOMPLETE","unknown");
                start(prefix+"RESTORE"); closeJournal();
                std::rethrow_exception(error);
            }
            // The tag takes priority if the checkpoint volume becomes unavailable.
            try { start(prefix+"RESTORE"); }
            catch (...) { restore(); throw; }
            restore(); closeJournal();
        };
        if (recovery) test(loadObject(journal)["classic"].toBool());
        if (!quick) {
            test(true); empty("GAP.EMPTY"); test(false);
        }
        if (extended) {
            for (auto family:{QString("Ultralight"),QString("NTAG213"),QString("NTAG215")}) {
                auto prefix=family+".";
                auto ref=fixture[family].toObject();
                if (!sim && !fixture.contains(family)) {
                    for (auto item:planRows("extended")) {
                        auto key=item.toObject()["stepId"].toString();
                        if (key.startsWith(prefix)) skip(key,"Нет зарегистрированного эталона "+family);
                    }
                    continue;
                }
                auto expected=sim?QString("01020304050607"):ref["uid"].toString().toUpper();
                std::unique_ptr<rfid::Reader> extra;
                if (sim) extra=std::make_unique<rfid::Reader>(("sim://"+family.toLower()).toUtf8().constData());
                else {
                    check(expected.size()==14 && ref["sha256"].toString().size()==64,"Неполный профиль "+family);
                    emit progress(-1,"WAIT","Приложите "+family+" · "+expected);
                    QElapsedTimer timer; timer.start();
                    while (true) {
                        check(!cancelled && timer.elapsed()<60000,"Не предъявлен "+family,"INCOMPLETE","reference");
                        try { if (uid(r.scan())==expected) break; }
                        catch (const rfid::Error &e) {if (e.code!=RFID_NO_CARD && e.code!=RFID_CARD_TIMEOUT) throw;}
                        QThread::msleep(150);
                    }
                }
                auto &reader=sim?*extra:r;
                activation(prefix,reader,expected,false);
                check(uid(reader.scan())==expected,"Сменился эталон");
                auto bytes=type2(prefix,reader,family=="Ultralight"?16:family=="NTAG213"?40:130);
                start(prefix+"IMAGE");
                auto hash=digest(bytes);
                metric("sha256",hash);
                check(sim || ref["sha256"]==hash,"Не совпал дамп "+family,"INCOMPLETE","reference");
                finish(sim?"Полный диапазон прочитан":"SHA-256 совпал");
            }
            start("END.POWER");
            if (sim) r.reboot();
            else {
                device.reset();
                check(ask("Отключите питание устройства и подтвердите снятие"),"Нет подтверждения");
                check(QSerialPortInfo(port).isNull(),"Отключение не обнаружено");
                check(ask("Подключите тот же экземпляр"),"Нет подтверждения");
                QThread::msleep(1500);
                check(!QSerialPortInfo(port).isNull(),"Выбранный порт не появился");
                device=std::make_unique<rfid::Reader>(port.toUtf8().constData());
            }
            check(device->chip().id==chip && equalBytes(device->factory(),factory),"Смена устройства");
            finish("Повторная идентификация выполнена");
        }
        start("END.PROFILE");
        auto &end=*device;
        end.ping();
        check(end.chip().id==chip && equalBytes(end.factory(),factory) && equalBytes(end.info(),info)
              && (!polling.interval_10ms || equalBytes(end.polling(),polling))
              && equalBytes(end.config(),cfg) && equalBytes(end.configStatus(),np)
              && end.led().first==mask && end.reset()==version,"Нарушена идентичность или конфигурация","REVIEW");
        finish("Профиль сохранён · штатный режим");
    } catch (const Finding &f) {failed(f);}
      catch (const rfid::Error &e) {failed({QString("SDK 0x%1").arg(hex(e.code)),"INCOMPLETE","unknown"},e.code);}
      catch (const std::exception &e) {failed({QString::fromUtf8(e.what())});}
    bool pending=QFile::exists(journal);
    for (int i=0;i<rows.size();i++) {
        auto row=rows[i].toObject();
        if (row["status"]!="WAIT") continue;
        row["status"]="BLOCKED";
        row["attempts"]=0;
        row["blockedBy"]=index>=0 ? rows[index].toObject()["stepId"].toString() : "STATION";
        row["description"]=reason.isEmpty() ? "Зависимость не выполнена" : reason;
        row["reason"]=row["description"];
        rows[i]=row;
    }
    auto decision=verdict(rows,true);
    if (!reason.isEmpty() && decision=="PASS") decision="INCOMPLETE";
    bool passed=decision=="PASS" && !pending;
    QString result=pending ? "RECOVERY" : !passed ? decision : sim ? "SIMULATED" :
                   quick ? "QUICK" : qualified ? "PASS" : "PILOT";
    static const QMap<QString,QString> labels={{"PASS","ГОДЕН"},{"FAIL","НЕ ГОДЕН"},
        {"RECOVERY","ТРЕБУЕТСЯ ВОССТАНОВЛЕНИЕ"},{"INCOMPLETE","НЕ ЗАВЕРШЕНО"},{"REVIEW","ТРЕБУЕТ ПРОВЕРКИ"},
        {"SIMULATED","СИМУЛЯЦИЯ · БЕЗ ДОПУСКА"},{"PILOT","ПИЛОТ · БЕЗ ДОПУСКА"},{"QUICK","ДИАГНОСТИКА · БЕЗ ДОПУСКА"}};
    report["steps"]=rows; report["finished"]=stamp(); report["durationMs"]=double(clock.elapsed());
    report["reason"]=reason; report["result"]=result; report["released"]=result=="PASS";
    report["conclusion"]=labels[result]; report["recoveryRequired"]=pending;
    store.close(report);
    auto verified=loadObject(store.dir+"/report.json");
    require(verified==report,"Ошибка проверки протокола");
    writePdf(store.dir+"/report.pdf",verified);
    emit updated(verified);
    emit progress(-1,result,store.dir+"/report.pdf");
    return pending ? 5 : result=="FAIL" ? 1 : result=="INCOMPLETE" ? 4 :
           (result=="REVIEW" || result=="PILOT") ? 3 : 0;
}
