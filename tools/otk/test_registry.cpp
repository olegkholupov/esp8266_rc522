#include "registry.h"
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QFile>
#include <QJsonArray>
#include <QTemporaryDir>
#include <windows.h>
#include <bcrypt.h>
#include <stdexcept>

#define CHECK(x) do { if (!(x)) throw std::runtime_error(#x); } while(false)
template<class F> void reject(F f) {
    try { f(); } catch (const std::exception &) { return; }
    throw std::runtime_error("Unexpected acceptance");
}
static void save(QString name,QByteArray bytes) {
    QFile f(name);
    CHECK(f.open(QIODevice::WriteOnly) && f.write(bytes)==bytes.size());
}

int main(int argc,char **argv) try {
    QCoreApplication app(argc,argv);
    QTemporaryDir tmp;
    CHECK(tmp.isValid());
    otk::Registry db(true,tmp.path());
    QString id="SIM-82",folder=tmp.path()+"/";
    QJsonObject p{{"id",id},{"operator","SIM"},{"module","M1"},{"supplier","Demo"},
                  {"board","RC522"},{"marking","Sim"},{"lot","Test"}};
    auto c=db.collect(p,{},{},false);
    CHECK(c["cycles"].toArray().isEmpty());
    auto request=[&](QString state){
        db.request(id,state,"QA","test only",QDate::currentDate().addDays(2),folder+state);
    };
    reject([&]{request("APPROVED");});
    reject([&]{db.read("../bad");});
    for(int i=1;i<=5;++i){
        p["module"]="M"+QString::number(i);
        for(int j=0;j<3;++j) c=db.collect(p,{},{},true);
        CHECK(c["state"]==(i<3?"DRAFT":i<5?"FROZEN":"VERIFIED"));
        reject([&]{db.collect(p,{},{},true);});
    }
    CHECK(c["cycles"].toArray().size()==15);
    BCRYPT_ALG_HANDLE alg{};
    BCRYPT_KEY_HANDLE key{};
    CHECK(!BCryptOpenAlgorithmProvider(&alg,BCRYPT_ECDSA_P256_ALGORITHM,nullptr,0));
    CHECK(!BCryptGenerateKeyPair(alg,&key,256,0) && !BCryptFinalizeKeyPair(key,0));
    BYTE pub[72];
    ULONG n{};
    CHECK(!BCryptExportKey(key,nullptr,BCRYPT_ECCPUBLIC_BLOB,pub,72,&n,0) && n==72);
    save(folder+"simulation/references/simulation-public.hex",QByteArray(reinterpret_cast<char*>(pub)+8,64).toHex());
    p["referenceId"]=id;
    p["referenceVersion"]=1;
    auto match=[&]{return db.evaluate82(p,c["sha256"].toString(),c["spiMHz"].toInt()).value("match").toBool();};
    CHECK(!match());
    for(QString state:{"APPROVED","SUSPENDED","REVOKED"}){
        request(state);
        QString path=folder+state;
        QFile file(path);
        CHECK(file.open(QIODevice::ReadOnly));
        auto bytes=file.readAll();
        file.close();
        auto hash=QCryptographicHash::hash(bytes,QCryptographicHash::Sha256);
        QByteArray sig(64,0);
        CHECK(!BCryptSignHash(key,nullptr,reinterpret_cast<PUCHAR>(hash.data()),32,
                              reinterpret_cast<PUCHAR>(sig.data()),64,&n,0) && n==64);
        save(path+".sig",sig);
        save(path,bytes+" ");
        reject([&]{db.install(path);});
        save(path,bytes);
        reject([&]{otk::Registry(false,tmp.path()).install(path);});
        CHECK(db.install(path)==id && db.decision(id)["state"]==state);
        CHECK(match()==(state=="APPROVED"));
        CHECK(!db.evaluate82(p,c["sha256"].toString(),c["spiMHz"].toInt(),"0.9.0").value("match").toBool());
        p["lot"]="Other";
        CHECK(!match());
        p["lot"]="Test";
        CHECK(!db.evaluate82(p,"bad",c["spiMHz"].toInt()).value("match").toBool());
        reject([&]{db.install(folder+"APPROVED");});
    }
    BCryptDestroyKey(key);
    BCryptCloseAlgorithmProvider(alg,0);
    return 0;
} catch(const std::exception &e) {
    qCritical("%s",e.what());
    return 1;
}
