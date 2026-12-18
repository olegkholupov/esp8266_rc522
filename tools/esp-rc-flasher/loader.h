#pragma once
#include <QString>
#include <QByteArray>
#include <functional>

namespace esp {
using Progress=std::function<void(int,QString)>;
// Empty path requests diagnostics only. Throws on transport or integrity failure.
QString readDevice(QString port,QString path,Progress progress);
enum class Action { Read, Install, Update, Restore, Verify, Compare };
QString flash(QString port,QString path,Progress progress,Action action,QString source,QString expectedMac,
              std::function<void()> beforeWrite={});
QByteArray slip(const QByteArray &raw);
QByteArray unpack(const QByteArray &encoded);
QByteArray sector(const QByteArray &packet, unsigned offset);
}
