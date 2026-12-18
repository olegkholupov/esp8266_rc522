#include "inspection.h"
#include "loader.h"
#include "package.h"
#include <QCoreApplication>
#include <QCommandLineParser>
#include <QTextStream>
#include <QMap>

int main(int argc,char **argv) {
    QCoreApplication app(argc,argv);
    app.setApplicationName("esp-rc-cli");
    app.setApplicationVersion(FLASHER_VERSION);
    QCommandLineParser parser;
    parser.setApplicationDescription("ESP-RC Flasher | ESP8266 diagnostics and firmware management");
    parser.addVersionOption();
    parser.addPositionalArgument("command","otk, info, backup, inspect, install (blank), update, verify, restore, compare","[command]");
    parser.addHelpOption();
    parser.addOptions({
        {"port","Serial port","name"},
        {"input","Package manifest or full backup","file"},
        {"confirm-mac","Authorize writing this device only","mac"},
        {"simulate","Run virtual readers only"},
        {"classic","Reference Classic UID (hex)","uid"},
        {"ntag","Reference NTAG216 UID (hex)","uid"},
        {"output","Report directory","path",InspectionRunner::dataPath()},
    });
    parser.process(app);
    const auto commands=parser.positionalArguments();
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
            esp::flash(parser.value("port"),write ? parser.value("output") : QString{},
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
            esp::readDevice(parser.value("port"),backup ? parser.value("output") : QString{},
                [](int pct,QString line){ if (pct%10==0) QTextStream(stdout)<<line<<Qt::endl; });
            return 0;
        } catch (const std::exception &e) {
            QTextStream(stderr)<<e.what()<<Qt::endl;
            return 1;
        }
    }
    if (parser.isSet("port")) parser.showHelp(2);
    if (!commands.isEmpty() && commands!=QStringList{"otk"}) parser.showHelp(2);
    Settings s{parser.value("classic").toUpper(),parser.value("ntag").toUpper(),
               parser.value("output"),parser.isSet("simulate"),false};
    if (!InspectionRunner::valid(s)) parser.showHelp(2);
    InspectionRunner runner(s);
    QObject::connect(&runner,&InspectionRunner::progress,[](int,QString state,QString msg){
        QTextStream(stdout)<<state<<"  "<<msg<<Qt::endl;
    });
    bool result=false;
    QObject::connect(&runner,&InspectionRunner::finished,[&](bool ok){result=ok;});
    runner.run();
    return result ? 0 : 1;
}
