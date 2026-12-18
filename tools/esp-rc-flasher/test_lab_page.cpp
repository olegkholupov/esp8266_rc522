#include "lab_page.h"
#include <QApplication>
#include <QElapsedTimer>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTableView>
#include <QThread>
#include <cstdio>

int main(int argc,char **argv) {
    QApplication app(argc,argv);
    bool hardware=argc==3 && app.arguments()[1]=="--hardware";
    if (!hardware && argc!=1) return 2;
    LabPage page;
    if (hardware) page.setPort(app.arguments()[2]);
    page.setSimulation(!hardware);
    page.show();
    int events=0;
    page.activity=[&](bool,QString){++events;};
    auto click=[&](QString id,int delta){
        int target=events+delta;
        auto button=page.findChild<QPushButton*>(id);
        if (!button || !button->isEnabled()) return false;
        button->click();
        QElapsedTimer clock;
        clock.start();
        while (events<target && clock.elapsed()<12000) {
            app.processEvents();
            QThread::msleep(2);
        }
        return events==target;
    };
    if (!click("primary",2) || !page.busy()) return 3;
    auto model=page.findChild<QTableView*>()->model();
    if (model->index(0x37,2).data().toString()!=(hardware ? "82" : "92")) return 4;
    for (QString id:{"traceStart","rfOff","rfOn","enableIrq","startTimer","status","stopTimer","clearIrq","traceStop"}) {
        if (!click(id,1) || !page.busy()) return 8;
        if (id=="rfOff" && (model->index(0x14,2).data().toString().toInt(nullptr,16)&3)) return 9;
    }
    if (!page.findChild<QPlainTextEdit*>("result")->toPlainText().contains("60 / 60")) return 10;
    for (QString id:{"loop","crc","selfTest","spi"}) {
        if (!click(id,1)) return 5;
        auto result=page.findChild<QPlainTextEdit*>("result")->toPlainText();
        std::puts(qPrintable(result));
        if (result.contains("FAIL") || !result.contains(hardware && id=="selfTest" ? "UNKNOWN" : "PASS")) return 6;
    }
    if (!click("primary",1) || page.busy()) return 7;
}
