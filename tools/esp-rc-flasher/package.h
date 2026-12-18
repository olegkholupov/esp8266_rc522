#pragma once
#include <QByteArray>
#include <QString>
namespace esp {
constexpr int capacity=0x400000;
struct Image {
    QByteArray app,boot,phy,dump;
    QString profile,version,mac;
    QByteArray target(const QByteArray &before,bool fresh) const;
};
Image loadImage(QString file,bool restore);
void saveIdentity(QString path,QString mac,QByteArray digest);
quint32 crc32(QByteArrayView data);
}
