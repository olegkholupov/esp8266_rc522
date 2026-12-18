#include "protocol.h"
#include "reference.h"
#include <QGuiApplication>
#include <QTemporaryDir>
#include <cstdio>
#define CHECK(x) do { if (!(x)) {std::fprintf(stderr,"Failed at %d: %s\n",__LINE__,#x);return 1;} } while(0)

int main(int argc,char **argv) {
    QGuiApplication app(argc,argv);
    QTemporaryDir tmp;
    CHECK(tmp.isValid());
    Settings s{"","",tmp.path(),true,false};
    s.profile="standard";
    QString base=tmp.path()+"/simulation";
    QString pending=base+"/pending.json";
    QJsonObject report;
    auto run=[&](QString cancelAt={}) {
        InspectionRunner runner(s);
        QObject::connect(&runner,&InspectionRunner::updated,[&](QJsonObject update) {
            report=update;
            if (cancelAt.isEmpty()) return;
            for (auto v:update["steps"].toArray()) {
                auto row=v.toObject();
                if (row["stepId"]==cancelAt && row["status"]=="PASS") runner.cancel();
            }
        });
        runner.run();
        return runner.code;
    };
    CHECK(run()==0 && report["result"]=="SIMULATED" && !report["released"].toBool());
    CHECK(report["CL.restored"].toBool() && report["NT.restored"].toBool());
    auto id=report["id"].toString();
    QString dir=base+"/runs/"+id;
    CHECK(otk::loadObject(dir+"/report.json")==report);
    QFile pdf(dir+"/report.pdf");
    CHECK(pdf.open(QIODevice::ReadOnly) && pdf.read(5)=="%PDF-");
    pdf.close();
    auto rows=report["steps"].toArray();
    CHECK(otk::verdict(rows,true)=="PASS" && otk::verdict(rows,false)=="REVIEW");
    CHECK(report["format"]=="esp-rc-otk/3");
    QMap<QString,QJsonObject> byId;
    for (auto v:rows) {
        auto row=v.toObject();
        auto key=row["stepId"].toString();
        CHECK(!byId.contains(key));
        byId.insert(key,row);
        if (row.contains("commandId")) {
            CHECK(row["commandId"]==key && row.contains("durationMs") && row.contains("sdkCode"));
            if (row["status"]=="SKIP")
                CHECK(!row["required"].toBool(true) && row["attempts"]==0 && !row["reason"].toString().isEmpty());
        }
    }
    for (int i=0;i<16;++i) {
        CHECK(byId["CL.AUTH."+QString::number(i)]["opcode"]=="0x60");
        CHECK(byId["CL.READ."+QString::number(i)]["attempts"]==4);
    }
    CHECK(byId["CL.REQA"]["status"]=="PASS" && byId["NT.HLTA"]["status"]=="PASS");
    CHECK(byId["NT.QUIET"]["slot"]==9 && byId["NT.WUPA.CL2.SEL"]["slot"]==14);
    CHECK(byId["NT.VERSION"]["opcode"]=="0x60" && byId["NT.READ"]["opcode"]=="0x30");
    CHECK(byId["NT.FAST"]["opcode"]=="0x3A" && byId["NT.WRITE"]["opcode"]=="0xA2");
    auto bad=rows[0].toObject();
    bad["status"]="FAIL"; bad["source"]="device"; rows[0]=bad;
    CHECK(otk::verdict(rows,true)=="FAIL");
    bad["source"]="station"; rows[0]=bad;
    CHECK(otk::verdict(rows,true)=="INCOMPLETE");
    CHECK(run("ESP.FLASH")==4 && !report["released"].toBool());
    CHECK(report["steps"].toArray().last().toObject()["status"]=="BLOCKED");
    CHECK(run("CL.WRITE")==4 && report["CL.restored"].toBool() && !QFile::exists(pending));
    CHECK(!report.contains("NT.restored"));
    CHECK(QFile::rename(dir+"/report.json",dir+"/current.json"));
    CHECK(run()==0 && otk::loadObject(dir+"/report.json")["result"]=="INCOMPLETE");
    otk::save(pending,{{"classic",true},{"uid","01020304"},{"original",QString(32,'0')},{"sha256",QString(64,'0')}});
    CHECK(run()==5 && QFile::exists(pending) && !report["released"].toBool());
    QLockFile lock(base+"/station.lock");
    CHECK(lock.tryLock() && run()==5);
    lock.unlock();
    QTemporaryDir badRoot;
    QFile file(badRoot.path()+"/file");
    CHECK(file.open(QIODevice::WriteOnly));
    s.root=file.fileName();
    CHECK(run()==5);
}
