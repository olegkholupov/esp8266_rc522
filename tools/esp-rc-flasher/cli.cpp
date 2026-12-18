#include "inspection.h"
#include "loader.h"
#include "package.h"
#include "lab_session.h"
#include <QGuiApplication>
#include "protocol.h"
#include "registry.h"
#include "reference.h"
#include <QJsonDocument>
#include <QJsonArray>
#include <QCommandLineParser>
#include <QTextStream>
#include <QMap>

static int references(const QStringList &args) {
    QCommandLineParser p;
    p.setApplicationDescription("ESP-RC Self-Test registry");
    p.addHelpOption();
    p.addPositionalArgument("operation","list | show | sample | collect | request | install");
    p.addOptions({
        {"simulate","Separate simulator registry"},
        {"port","Selected reader port","port"},
        {"reference","Reference ID","id"},
        {"input","Metadata or signed decision JSON","file"},
        {"standard","Physical Standard JSON for cycle 3","file"},
        {"cold","Operator confirms a full power cycle"},
        {"state","APPROVED, SUSPENDED or REVOKED","state"},
        {"reviewer","Quality reviewer","name"},
        {"reason","Decision reason","text"},
        {"until","Review date in ISO format","date"},
        {"output","New decision file","file"}});
    if (!p.parse(args) || p.isSet("help") || p.positionalArguments().size()!=1)
        p.showHelp(p.isSet("help") ? 0 : 2);
    auto op=p.positionalArguments().first();
    bool sim=p.isSet("simulate"),capture=op=="collect" || op=="sample";
    if (p.isSet("port")!=(capture && !sim) || (p.isSet("cold")!=(op=="collect")) ||
        (p.isSet("standard") && op!="collect")) p.showHelp(2);
    try {
        otk::Registry registry(sim);
        auto id=p.value("reference");
        QTextStream out(stdout);
        if (op=="list") {
            for (auto k:registry.ids()) {
                auto c=registry.read(k);
                registry.decision(k);
                out<<k<<"  "<<c["state"].toString()<<"  "<<c["cycles"].toArray().size()<<"/15  "
                   <<c["sha256"].toString()<<Qt::endl;
            }
            return 0;
        }
        if (capture) {
            auto meta=otk::loadObject(p.value("input"));
            id=meta["id"].toString();
            registry.collect(meta,p.value("port"),p.value("standard"),op=="collect");
        } else if (op=="request") {
            registry.request(id,p.value("state"),p.value("reviewer"),p.value("reason"),
                             QDate::fromString(p.value("until"),Qt::ISODate),p.value("output"));
            out<<p.value("output")<<Qt::endl;
            return 0;
        } else if (op=="install") id=registry.install(p.value("input"));
        else if (op!="show") p.showHelp(2);
        auto c=registry.read(id);
        registry.decision(id);
        if (op=="show") out<<QJsonDocument(c).toJson()<<Qt::endl;
        else out<<id<<"  "<<c["state"].toString()<<"  "<<c["cycles"].toArray().size()
                <<"/15  "<<c["sha256"].toString()<<Qt::endl<<registry.path(id)<<Qt::endl;
        return c["state"]=="INVESTIGATION" ? 3 : 0;
    } catch (const std::exception &e) {
        QTextStream(stderr)<<QString::fromUtf8(e.what())<<Qt::endl;
        return 1;
    }
}

int main(int argc,char **argv) {
#ifndef Q_OS_WIN
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM")) qputenv("QT_QPA_PLATFORM","offscreen");
#endif
    QGuiApplication app(argc,argv);
    app.setApplicationName("esp-rc-cli");
    app.setApplicationVersion(FLASHER_VERSION);
    if (app.arguments().value(1)=="refs") return references(app.arguments().mid(1));
    QCommandLineParser parser;
    parser.setApplicationDescription("ESP-RC Flasher | ESP8266 diagnostics and firmware management");
    parser.addVersionOption();
    parser.addPositionalArgument("command","otk, refs, inventory, watch, watch-many, lab, info, backup, inspect, install (blank), update, verify, restore, compare","[command]");
    parser.addHelpOption();
    parser.addOptions({
        {"port","Serial port","name"},
        {"input","Package manifest or full backup","file"},
        {"confirm-mac","Authorize writing this device only","mac"},
        {"simulate","Run virtual readers only"},
        {"profile","Inspection profile: legacy, quick, standard, extended","name","legacy"},
        {"station","Local inspection fixture JSON","file"},
        {"operator","Operator name","name"},
        {"interactive","Ask operator for LED and fixture confirmation"},
        {"classic","Reference Classic UID (hex)","uid"},
        {"ntag","Reference NTAG216 UID (hex)","uid"},
        {"output","Report directory","path",InspectionRunner::dataPath()},
    });
    parser.process(app);
    const auto commands=parser.positionalArguments();
    if (commands!=QStringList{"otk"} && (parser.isSet("profile") || parser.isSet("station") ||
        parser.isSet("operator") || parser.isSet("interactive"))) parser.showHelp(2);
    const auto port=parser.value("port").trimmed();
    if (commands!=QStringList{"inspect"} &&
        (parser.isSet("simulate") ? parser.isSet("port") : !InspectionRunner::validPort(port))) {
        QTextStream(stderr)<<"Specify --port for hardware only"<<Qt::endl;
        return 2;
    }
    if (commands==QStringList{"watch"} || commands==QStringList{"inventory"} || commands==QStringList{"watch-many"}) {
        if (parser.optionNames().size()!=1) parser.showHelp(2);
        try {
            bool sim=parser.isSet("simulate");
            auto root=InspectionRunner::dataPath()+(sim?"/simulation":"");
            QLockFile lock(root+"/station.lock");
            otk::require(QDir().mkpath(root) && lock.tryLock() && !QFile::exists(root+"/pending.json"),
                         "Station busy or recovery required");
            bool multi=commands.first()!="watch";
            rfid::Reader r(sim?(multi?"sim://multi":"sim://"):port.toUtf8().constData());
            if (commands.first()=="inventory") {
                auto field=r.inventory();
                QTextStream output(stdout);
                output<<"Cards "<<int(field.count)<<" · UID collisions "<<int(field.collisions)
                      <<" · ATQA collisions "<<int(field.atqa_collisions)<<Qt::endl;
                for (int i=0;i<field.count;i++) {
                    auto &c=field.cards[i];
                    output<<QByteArray(reinterpret_cast<const char*>(c.uid),c.length).toHex().toUpper()
                          <<" · SAK 0x"<<QString::number(c.sak,16)<<Qt::endl;
                }
                if (field.truncated) output<<"TRUNCATED"<<Qt::endl;
                return field.truncated ? 3 : 0;
            }
            auto p=r.polling();
            QTextStream out(stdout);
            out<<"Polling "<<10*p.interval_10ms<<" ms, insert "<<int(p.insert_count)
               <<", remove "<<int(p.remove_count)<<Qt::endl;
            if (multi) r.watchMulti(); else r.watchBegin();
            const char *names[]={"None","CardInserted","CardRemoved","CardChanged",
                                 "ReaderConnected","ReaderDisconnected","ReaderError"};
            auto uid=[](const uint8_t *v,int n) {
                return QByteArray(reinterpret_cast<const char*>(v),n).toHex().toUpper();
            };
            for (;;) {
                auto e=r.waitEvent();
                if (!e.kind) continue;
                out<<names[e.kind]<<" #"<<e.sequence<<" "<<e.uptime_ms<<" ms "
                   <<uid(e.previous,e.previous_length)<<" -> "<<uid(e.uid,e.length);
                if (e.error) out<<" error=0x"<<QString::number(e.error,16);
                if (e.overflow) out<<" OVERFLOW";
                out<<Qt::endl;
                if (e.kind==RFID_READER_DISCONNECTED) return 1;
                if (sim && multi) {if (e.sequence>=6) break; continue;}
                if (sim && e.kind==RFID_CARD_INSERTED) r.simulateTag(2);
                if (sim && e.kind==RFID_CARD_CHANGED) r.simulateTag(0);
                if (sim && e.kind==RFID_CARD_REMOVED) break;
            }
            r.watchEnd();
            return 0;
        } catch (const std::exception &e) {
            QTextStream(stderr)<<e.what()<<Qt::endl;
            return 1;
        }
    }
    if (commands==QStringList{"lab"}) {
        if (parser.optionNames().size()!=1) parser.showHelp(2);
        try {
            LabSession lab;
            QTextStream out(stdout);
            out<<lab.open(parser.isSet("simulate"),port)<<Qt::endl;
            if (lab.extended) {
                lab.device().traceStart();
                out<<lab.control(RFID_LAB_STATUS)<<Qt::endl<<lab.trace()<<Qt::endl;
            }
            auto fifo=lab.fifoTest();
            out<<fifo<<Qt::endl;
            uint8_t verdict;
            uint8_t bytes[]={0x30,4};
            out<<"CRC-A "<<LabSession::hex(lab.device().crcA(bytes,2),4)<<Qt::endl;
            auto test=lab.selfTest(&verdict);
            out<<test<<Qt::endl;
            bool failed=verdict==RFID_TEST_FAIL || verdict==RFID_TEST_UNSTABLE;
            for (int mhz:{1,2,4,8}) {
                unsigned errors;
                auto result=lab.spi(1024,mhz,&errors);
                out<<result<<Qt::endl;
                failed|=errors!=0;
            }
            lab.close();
            return failed ? 1 : verdict==RFID_TEST_UNKNOWN ? 3 : 0;
        } catch (const std::exception &e) {
            QTextStream(stderr)<<e.what()<<Qt::endl;
            return 1;
        }
    }
    if (commands==QStringList{"inspect"}) {
        if (parser.optionNames()!=QStringList{"input"}) parser.showHelp(2);
        try {
            auto image=esp::loadImage(parser.value("input"),false);
            QTextStream(stdout)<<"D1 mini "<<image.profile<<" "<<image.version
                <<" app1 "<<image.app.size()<<" bytes"<<Qt::endl;
            return 0;
        } catch (const std::exception &e) {
            QTextStream(stderr)<<e.what()<<Qt::endl;
            return 1;
        }
    }
    const QMap<QString,esp::Action> modes={{"install",esp::Action::Install},{"update",esp::Action::Update},
        {"restore",esp::Action::Restore},{"verify",esp::Action::Verify},{"compare",esp::Action::Compare}};
    if (commands.size()==1 && modes.contains(commands.first())) {
        auto mode=modes[commands.first()];
        bool write=mode!=esp::Action::Verify && mode!=esp::Action::Compare;
        if (!parser.isSet("input") || parser.isSet("simulate") || parser.isSet("classic") || parser.isSet("ntag")
            || parser.isSet("output")!=write || parser.isSet("confirm-mac")!=write) parser.showHelp(2);
        try {
            esp::flash(port,write ? parser.value("output") : QString{},
                [](int pct,QString line){if (pct%10==0) QTextStream(stdout)<<line<<Qt::endl;},
                mode,parser.value("input"),parser.value("confirm-mac"));
            return 0;
        } catch (const std::exception &e) {
            QTextStream(stderr)<<e.what()<<Qt::endl;
            return 1;
        }
    }
    if (parser.isSet("input") || parser.isSet("confirm-mac")) parser.showHelp(2);
    if (commands==QStringList{"info"} || commands==QStringList{"backup"}) {
        const bool backup=commands.first()=="backup";
        if (parser.isSet("simulate") || parser.isSet("classic") || parser.isSet("ntag")
            || parser.isSet("output")!=backup || (backup && parser.value("output").isEmpty()))
            parser.showHelp(2);
        try {
            esp::readDevice(port,backup ? parser.value("output") : QString{},
                [](int pct,QString line){ if (pct%10==0) QTextStream(stdout)<<line<<Qt::endl; });
            return 0;
        } catch (const std::exception &e) {
            QTextStream(stderr)<<e.what()<<Qt::endl;
            return 1;
        }
    }

    if (!commands.isEmpty() && commands!=QStringList{"otk"}) parser.showHelp(2);
    Settings s{parser.value("classic").toUpper(),parser.value("ntag").toUpper(),
               parser.value("output"),parser.isSet("simulate"),false};
    s.port=port;
    s.profile=parser.value("profile");
    s.stationFile=parser.value("station");
    s.operatorName=parser.value("operator");
    if (!QStringList{"legacy","quick","standard","extended"}.contains(s.profile)) parser.showHelp(2);
    if (s.profile=="legacy" && (parser.isSet("station") || parser.isSet("operator") || parser.isSet("interactive"))) parser.showHelp(2);
    if (parser.isSet("interactive")) s.confirm=[](QString prompt) {
        QTextStream(stdout)<<prompt<<" [y/N]"<<Qt::endl;
        static QTextStream input(stdin);
        return input.readLine().trimmed().toLower()=="y";
    };
    if (!InspectionRunner::valid(s)) parser.showHelp(2);
    if (!s.simulation && (s.profile=="standard" || s.profile=="extended") && s.stationFile.isEmpty())
        parser.showHelp(2);
    if (s.profile!="legacy") QTextStream(stdout)<<"Статус | Название | Описание"<<Qt::endl;
    InspectionRunner runner(s);
    QObject::connect(&runner,&InspectionRunner::progress,[&](int,QString state,QString msg){
        QTextStream(stdout)<<state<<(s.profile=="legacy"?"  ":" | ")<<msg<<Qt::endl;
    });
    bool result=false;
    QObject::connect(&runner,&InspectionRunner::finished,[&](bool ok){result=ok;});
    runner.run();
    return s.profile=="legacy" ? (result ? 0 : 1) : runner.code;
}
