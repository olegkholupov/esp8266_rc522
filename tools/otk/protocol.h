#pragma once
#include <QJsonObject>
#include <QJsonArray>
#include <QString>

namespace otk {
QString statusText(QString status);
QJsonArray planRows(QString profile,bool legacy=false,bool phases=true);
QJsonObject loadObject(const QString &path);
void writePdf(const QString &path,const QJsonObject &report);
QString verdict(const QJsonArray &steps,bool qualified);
}
