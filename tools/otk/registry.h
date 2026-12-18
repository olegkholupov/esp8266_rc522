#pragma once
#include <QDate>
#include <QJsonObject>
#include <QStringList>

namespace otk {
class Registry {
    bool sim;
    QString root,dir;
    QByteArray trustedKey() const;
public:
    explicit Registry(bool simulation,QString base={});
    QString path(QString id) const;
    QStringList ids() const;
    QJsonObject read(QString id) const;
    QJsonObject collect(const QJsonObject &params,QString port,QString reportPath,bool cold);
    QJsonObject decision(QString id) const;
    void request(QString id,QString state,QString reviewer,QString reason,QDate until,QString destination) const;
    QString install(QString pathToPackage);
    QJsonObject evaluate82(const QJsonObject &fixture,QString actual,int spi,QString firmware="0.16.0") const;
};
}
