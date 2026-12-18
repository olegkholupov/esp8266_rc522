#pragma once
#include <QWidget>
#include <functional>
class QThread;
class QTableView;
class QLabel;
class QPlainTextEdit;
class QStandardItemModel;
class RegistryPage final: public QWidget {
    bool simulation=false;
    QString port;
    QTableView *table;
    QStandardItemModel *model;
    QLabel *status;
    QPlainTextEdit *details;
    QThread *worker=nullptr;
    QString selected() const;
    void refresh(QString id={});
    void display();
    void capture(bool cold);
    void exportRequest();
    void install();
public:
    RegistryPage();
    ~RegistryPage() override;
    bool busy() const {return worker!=nullptr;}
    void setMode(bool sim,QString selectedPort);
    std::function<void(bool,QString)> activity;
};
