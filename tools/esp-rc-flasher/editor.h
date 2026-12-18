#pragma once
#include "configuration.h"
#include <QWidget>
#include <functional>
class QLineEdit;
class QComboBox;
class QSpinBox;
class QLabel;
class QPushButton;
class Editor final : public QWidget {
    config::Session service;
    config::Snapshot current;
    bool simulated=false, filling=false;
    QThread *worker=nullptr;
    QLineEdit *name;
    QSpinBox *timeout;
    QComboBox *gain,*spi,*cpu,*cs,*rst,*irq;
    QWidget *panel;
    QLabel *passport,*summary,*message,*state,*active;
    QPushButton *details;
    QPushButton *apply,*save,*reload,*defaults,*reboot,*exportButton;
    void updateActions();
    void fill(const config::Values &values);
    config::Values values() const;
    void render();
    void execute(config::Op op);
    void result(QString text,bool failed=false);
public:
    Editor();
    ~Editor() override;
    bool busy() const { return worker!=nullptr; }
    void setSimulation(bool on);
    void invalidate();
    void importFile(QString path);
    void exportFile(QString path);
    std::function<void(bool,QString)> activity;
};
