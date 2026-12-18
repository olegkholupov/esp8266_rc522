#include "inspection.h"
#include <QCoreApplication>
#include <QFile>
#include <QDir>
#include <QTemporaryDir>
#include <QJsonDocument>
#include <QCryptographicHash>
#include "rfid.hpp"

int main(int argc,char **argv) {
    QCoreApplication app(argc,argv);
    QTemporaryDir tmp;
    if (!tmp.isValid() || !QDir(tmp.path()).mkdir("simulation")) return 1;
    QString path=tmp.path()+"/simulation/pending.json";
    Settings s{"","",tmp.path(),true,false};
    auto run=[&] {
        InspectionRunner runner(s);
        QString state;
        QObject::connect(&runner,&InspectionRunner::progress,[&](int row,QString code,QString) {
            if (row<0) state=code;
        });
        runner.run();
        return state;
    };
    auto prepare=[&](QString hash) {
        QFile f(path);
        if (!f.open(QIODevice::WriteOnly)) return false;
        QJsonObject entry{{"uid","01020304"},{"classic",true},
                          {"original",QString(32,'0')},{"sha256",hash}};
        return f.write(QJsonDocument(entry).toJson())>0;
    };
    if (!prepare(QString(64,'0')) || run()!="RECOVERY" || !QFile::exists(path)) return 2;
    rfid::Reader r("sim://otk-classic");
    auto d=r.classicDump({255,255,255,255,255,255});
    auto hash=QCryptographicHash::hash(QByteArray(reinterpret_cast<char*>(d.data),1024),
                                      QCryptographicHash::Sha256).toHex();
    if (!prepare(QString::fromLatin1(hash)) || run()!="FAIL" || QFile::exists(path)) return 3;
    return run()=="SIMULATED" ? 0 : 4;
}
