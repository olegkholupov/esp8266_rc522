#pragma once
#include <QObject>
#include <QString>
#include <QJsonObject>
#include <functional>
#include <atomic>

struct Settings {
    QString classic, ntag, root;
    bool simulation=false, continuous=false;
    QString profile="legacy",stationFile,operatorName;
    std::function<bool(QString)> confirm;
    QString port;
};

class InspectionRunner final : public QObject {
    Q_OBJECT
public:
    explicit InspectionRunner(Settings settings);
    static QString dataPath();
    static bool valid(const Settings &settings);
    static bool validPort(const QString &port);
    int code=4;
    void cancel() { cancelled.store(true); }
public slots:
    void run();
signals:
    void updated(QJsonObject report);
    void progress(int row, QString state, QString message);
    void finished(bool passed);
private:
    Settings settings;
    std::atomic_bool cancelled{false};
    int accept(const QString &port);
    bool inspect(const QString &port);
};
