#pragma once
#include "lab_session.h"
#include <QWidget>
#include <functional>
class QLabel;
class QTableView;
class QStandardItemModel;
class QPlainTextEdit;
class QSpinBox;
class QPushButton;
class QTimer;

class LabPage final: public QWidget {
    enum class Task { Begin, End, Keep, Run };
    LabSession lab;
    QString selectedPort;
    QThread *worker=nullptr;
    QTimer *heartbeat;
    QWidget *panel,*engineering;
    QPushButton *toggle,*write;
    QLabel *status,*selection;
    QSpinBox *bits;
    QTableView *table;
    QStandardItemModel *model;
    QPlainTextEdit *output;
    LabSession::Snapshot previous{};
    bool simulate=false,closing=false,haveSnapshot=false;
    void selected();
    void render(const LabSession::Snapshot &data);
    void run(Task task,std::function<QString()> action={});
public:
    LabPage();
    ~LabPage() override;
    bool busy() const {return worker || lab.active();}
    void stop();
    void setPort(QString port) { selectedPort=port; setSimulation(simulate); }
    void setSimulation(bool on);
    std::function<void(bool,QString)> activity;
};
