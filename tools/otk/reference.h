#pragma once
#include "inspection.h"
#include "rfid.hpp"
#include <QSerialPortInfo>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QSaveFile>
#include <QJsonDocument>
#include <QJsonArray>
#include <QCryptographicHash>
#include <QLockFile>
#include <QStandardPaths>
#include <QRegularExpression>
#include <QThread>
#include <QElapsedTimer>
#include <QUuid>
#include <algorithm>
#include <memory>

namespace otk {
inline void require(bool ok, const char *why) {
    if (!ok) throw std::runtime_error(why);
}
inline QString stamp() { return QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs); }
inline QString digest(const QByteArray &v) {
    return QString::fromLatin1(QCryptographicHash::hash(v,QCryptographicHash::Sha256).toHex());
}
inline void save(const QString &path,const QJsonObject &obj) {
    QSaveFile file(path);
    auto bytes=QJsonDocument(obj).toJson();
    require(file.open(QIODevice::WriteOnly) && file.write(bytes)==bytes.size() && file.commit(),
            "Не удалось сохранить файл ОТК");
}
inline QString uid(const rfid_card_v1 &card) {
    return QString::fromLatin1(QByteArray(reinterpret_cast<const char*>(card.uid),card.length).toHex().toUpper());
}

struct ReferenceTag {
    rfid::Reader &reader;
    bool classic;
    QString expected;
    rfid::Reader::Key key{255,255,255,255,255,255};
    int offset() const { return classic ? 64 : 56; }
    int length() const { return classic ? 16 : 4; }
    void identify(const rfid_card_v1 &c) {
        require(uid(c)==expected && c.sak==(classic ? 8 : 0),"Сменена эталонная метка");
        if (!classic) require(reader.type2Info().last_page==225,"Ожидалась NTAG216");
    }
    void select() {
        identify(reader.scan());
        if (classic) reader.classicAuth(4,key);
    }
    QByteArray image() {
        if (classic) {
            auto d=reader.classicDump(key);
            identify(d.card);
            require(d.count==64 && std::all_of(d.status,d.status+64,[](auto x){return x==0;}),
                    "Неполный дамп Classic");
            return QByteArray(reinterpret_cast<const char*>(d.data),1024);
        }
        select();
        auto a=reader.type2Read(0,226);
        require(a==reader.type2Read(0,226,true),"READ и FAST_READ расходятся");
        return QByteArray(reinterpret_cast<const char*>(a.data()),a.size());
    }
    QByteArray read() {
        select();
        if (classic) {
            auto a=reader.classicRead(4);
            return QByteArray(reinterpret_cast<const char*>(a.data()),16);
        }
        auto a=reader.type2Read(14);
        return QByteArray(reinterpret_cast<const char*>(a.data()),4);
    }
    void write(const QByteArray &value) {
        require(value.size()==length(),"Неверный размер данных");
        select();
        if (classic) {
            std::array<uint8_t,16> b{};
            std::copy_n(value.constData(),b.size(),b.begin());
            reader.classicWrite(4,b);
        } else {
            std::array<uint8_t,4> b{};
            std::copy_n(value.constData(),b.size(),b.begin());
            reader.type2Write(14,b);
        }
    }
};
}
