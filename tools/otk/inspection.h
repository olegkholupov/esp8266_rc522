#pragma once
#include <QObject>
#include <QString>
#include <QJsonObject>
#include <functional>
#include <atomic>

struct Settings {
    QString classic, ntag, root;
    bool simulation=false, continuous=false;
};

class InspectionRunner final : public QObject {
    Q_OBJECT
public:
    explicit InspectionRunner(Settings settings);
    static QString dataPath();
    static bool valid(const Settings &settings);
    static QStringList ports();
    void cancel() { cancelled.store(true); }
public slots:
    void run();
signals:
    void progress(int row, QString state, QString message);
    void finished(bool passed);
private:
    Settings settings;
    std::atomic_bool cancelled{false};
    bool inspect(const QString &port);
};
