#include "package.h"
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QCryptographicHash>
#include <QRegularExpression>
#include <QtEndian>
#include <stdexcept>

namespace esp {
static void require(bool valid,const char *reason) {
    if (!valid) throw std::runtime_error(reason);
}
quint32 crc32(QByteArrayView data) {
    quint32 crc=~0u;
    for (unsigned char c:data) {
        crc^=c;
        for (int i=0;i<8;i++) crc=(crc>>1)^((0u-(crc&1))&0xedb88320u);
    }
    return ~crc;
}
static QByteArray bytes(QString path,int limit) {
    QFile f(path);
    require(f.open(QIODevice::ReadOnly) && f.size()>0 && f.size()<=limit,"Missing or oversized image");
    auto data=f.read(limit+1);
    require(data.size()==f.size() && data.size()<=limit,"Image read failed");
    return data;
}
static QByteArray digest(const QByteArray &data) {
    return QCryptographicHash::hash(data,QCryptographicHash::Sha256).toHex();
}
void saveIdentity(QString path,QString mac,QByteArray hash) {
    QFile f(path+".json");
    auto meta=QJsonDocument(QJsonObject{{"mac",mac},{"sha256",QString::fromLatin1(hash)}}).toJson();
    require(f.open(QIODevice::WriteOnly|QIODevice::NewOnly) && f.write(meta)==meta.size()
            && f.flush(),"Cannot save backup identity");
}
// App1 images have an outer IROM segment and a nested ESP RAM image.
static void validateSegments(const QByteArray &app) {
    auto field=[&](qsizetype offset) {
        require(offset>=0 && offset<=app.size()-4,"Truncated segment");
        return qFromLittleEndian<quint32>(app.constData()+offset);
    };
    qsizetype pos=16+qint64(field(12));
    require(field(8)==0 && pos>16 && pos<=app.size()-8 &&
        app.mid(pos,8)==QByteArray::fromHex("e903024004001040"),"Invalid RAM image");
    pos+=8;
    unsigned checksum=0xef;
    bool entry=false;
    for (int i=0;i<3;i++) {
        const auto address=field(pos);
        const auto count=field(pos+4);
        pos+=8;
        const auto end=quint64(address)+count;
        require(count && !(count%4) && count<=app.size()-pos &&
            ((address>=0x3ffe8000 && end<=0x40000000) ||
             (address>=0x40100000 && end<=0x40108000)),"Invalid RAM segment");
        entry|=address<=0x40100004 && end>0x40100004;
        for (unsigned j=0;j<count;j++) checksum^=quint8(app[pos++]);
    }
    require(entry && (pos/16+1)*16+4==app.size() &&
        checksum==quint8(app[app.size()-5]),"Application checksum mismatch");
}
Image loadImage(QString path,bool restore) {
    auto m=QJsonDocument::fromJson(bytes(restore ? path+".json" : path,8192)).object();
    Image image;
    if (restore) {
        image.mac=m["mac"].toString();
        image.dump=bytes(path,capacity);
        require(!image.mac.isEmpty() && image.dump.size()==capacity &&
                digest(image.dump)==m["sha256"].toString().toLatin1(),"Invalid backup identity or hash");
        return image;
    }
    image.profile=m["profile"].toString();
    image.version=m["version"].toString();
    require(m["format"].toInt()==1 && m["board"]=="d1_mini" && m["map"].toInt()==4 &&
        (image.profile=="default" || image.profile=="polling") &&
        QRegularExpression(R"(^[0-9]+\.[0-9]+\.[0-9]+$)").match(image.version).hasMatch(),"Unsupported package");
    auto part=[&](QString name,int limit) {
        auto data=bytes(QFileInfo(path).absolutePath()+"/"+name,limit);
        require(digest(data)==m["sha256"].toObject()[name].toString().toLatin1(),"Invalid package hash");
        return data;
    };
    image.boot=part("boot.bin",4096);
    image.phy=part("phy.bin",4096);
    require(digest(image.boot)=="0f9fffeab7c2647c1129f02df80eef6727f03b49e84ee4641e56de00a4985ab8"
         && digest(image.phy)=="b2218087cf938ce665b26ac049f7d146677c70fe2909205a4d0e6a58aef0e4b3",
         "Unsupported bootloader or PHY");
    image.app=part("reader.bin",0x6a000);
    require(image.app.size()>32 && image.app.startsWith(QByteArray::fromHex("ea04024004001040")),
            "Expected ESP8266 app1 DIO map 4");
    validateSegments(image.app);
    auto crc=crc32(QByteArrayView(image.app).chopped(4));
    require((crc&0x80000000u ? ~crc : crc+1)==qFromLittleEndian<quint32>(image.app.constEnd()-4),
            "Application CRC mismatch");
    return image;
}

QByteArray Image::target(const QByteArray &before,bool fresh) const {
    require(before.size()==capacity,"Expected 4 MiB");
    if (!dump.isEmpty()) return dump;
    QByteArray result=before;
    if (fresh) {
        require(before==QByteArray(capacity,char(255)),"Initial install requires blank flash");
        result.replace(0,boot.size(),boot);
        result.replace(0x3fc000,phy.size(),phy);
    } else {
        require(before.startsWith(boot),"Bootloader mismatch");
    }
    // Preserve all bytes outside the app1 image, including the final sector tail.
    result.replace(4096,app.size(),app);
    return result;
}
}
