#include "loader.h"
#include "package.h"
#include <QTemporaryDir>
#include <QFile>
#include <QCryptographicHash>
#include <QByteArray>
#include <stdexcept>

template<class F> bool rejects(F operation) {
    try { operation(); }
    catch (const std::runtime_error &) { return true; }
    return false;
}
int main() {
    auto raw=QByteArray::fromHex("00c0dbff");
    auto frame=esp::slip(raw);
    if (frame.toHex()!="c000dbdcdbddffc0" || esp::unpack(frame.mid(1,frame.size()-2))!=raw) return 1;
    if (!rejects([]{esp::unpack("\xdb");}) || !rejects([]{esp::unpack("\xdb\x01");})) return 2;
    QByteArray data(4096,0);
    auto packet=QByteArray::fromHex("00100000")+data+QByteArray::fromHex("11001cc7");
    if (esp::sector(packet,4096)!=data) return 3;
    if (!rejects([&]{esp::sector(packet,0);})) return 4;
    packet[24]=1;
    if (!rejects([&]{esp::sector(packet,4096);})) return 5;
    packet.chop(1);
    if (!rejects([&]{esp::sector(packet,4096);})) return 6;
    esp::Image pkg;
    pkg.app=QByteArray(4100,'X');
    pkg.boot="BOOT";
    pkg.phy="PHY";
    QByteArray blank(esp::capacity,char(255));
    auto first=pkg.target(blank,true);
    if (!first.startsWith("BOOT") || first.mid(4096,4100)!=pkg.app ||
        first.mid(0x3fc000,3)!="PHY") return 7;
    if (!rejects([&]{pkg.target(first,true);}) || !rejects([&]{pkg.target(blank,false);})) return 8;
    first[0x100000]='A';
    pkg.app="NEW";
    auto updated=pkg.target(first,false);
    if (updated.mid(4096,3)!="NEW" || updated.mid(4099)!=first.mid(4099)
        || updated.left(4096)!=first.left(4096)) return 9;
    QTemporaryDir tmp;
    QString path=tmp.filePath("dump.bin");
    QFile output(path);
    if (!output.open(QIODevice::NewOnly|QIODevice::WriteOnly) || output.write(first)!=first.size()) return 10;
    output.close();
    esp::saveIdentity(path,"00:01:02:03:04:05",QCryptographicHash::hash(first,QCryptographicHash::Sha256).toHex());
    if (esp::loadImage(path,true).target(updated,false)!=first) return 11;
    if (!output.open(QIODevice::ReadWrite) || output.write("!",1)!=1) return 12;
    output.close();
    if (!rejects([&]{esp::loadImage(path,true);})) return 13;
    if (!rejects([&]{esp::loadImage(path+".json",false);})) return 14;
    if (esp::crc32(QByteArray("123456789"))!=0xcbf43926) return 15;
    if (!rejects([&]{esp::saveIdentity(path,"other",{});})) return 16;
}
