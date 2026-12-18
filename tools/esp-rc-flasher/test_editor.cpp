#include "editor.h"
#include <QSpinBox>
#include <QCheckBox>
#include <QApplication>
#include <QComboBox>
#include <QElapsedTimer>
#include <QFile>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QTemporaryDir>
#include <QThread>
#include <QTimer>
#include <cstdio>

#define CHECK(x) do { if (!(x)) { std::fprintf(stderr,"Failed at %d: %s\n",__LINE__,#x);return 1; } } while (0)
int main(int argc,char **argv) {
    QApplication app(argc,argv);
    bool hardware=argc==4 && app.arguments()[1]=="--hardware";
    CHECK(hardware || argc==1);
    Editor page;
    if (hardware) page.setPort(app.arguments()[3]);
    page.setSimulation(!hardware);
    page.resize(880,530);
    page.show();
    QTemporaryDir tmp;
    CHECK(tmp.isValid());
    auto button=[&](QString id){return page.findChild<QPushButton*>(id);};
    auto label=[&](QString id){auto l=page.findChild<QLabel*>(id); return l ? l->text() : QString{};};
    auto name=page.findChild<QLineEdit*>("name");
    auto irq=page.findChild<QComboBox*>("irq");
    auto click=[&](QString id){
        auto b=button(id);
        if (!b || !b->isEnabled()) return false;
        b->click();
        QElapsedTimer clock;
        clock.start();
        while (page.busy() && clock.elapsed()<12000) {
            app.processEvents();
            QThread::msleep(5);
        }
        app.processEvents();
        std::puts(qPrintable(label("message")));
        return !page.busy() && name->isEnabled();
    };
    CHECK(click("read"));
    CHECK(label("passport").contains(hardware ? app.arguments()[2] : "SIM-0001"));
    CHECK(button("primary")->isEnabled()==!hardware && !button("apply")->isEnabled());
    bool shown=false;
    QTimer::singleShot(0,&page,[&]{
        if (auto dialog=qobject_cast<QDialog*>(QApplication::activeModalWidget())) {
            for (auto *l:dialog->findChildren<QLabel*>())
                if (l->text()==(hardware ? app.arguments()[2] : "SIM-0001")) shown=true;
            dialog->reject();
        }
    });
    button("details")->click();
    CHECK(shown);
    auto original=name->text();
    auto summary=label("summary");
    auto path=tmp.filePath("profile.json");
    page.exportFile(path);
    QFile file(path);
    CHECK(file.open(QIODevice::ReadOnly));
    auto data=file.readAll();
    file.close();
    CHECK(!data.contains("serial") && !data.contains("SIM-0001"));
    auto ready=page.findChild<QCheckBox*>("led0");
    CHECK(ready && ready->isChecked() && data.contains("led_mask"));
    ready->click();
    CHECK(button("apply")->isEnabled());
    page.importFile(path);
    CHECK(ready->isChecked() && !button("apply")->isEnabled());
    auto oldIrq=irq->currentIndex();
    irq->setCurrentIndex(irq->findData(4));
    CHECK(!button("apply")->isEnabled() && !button("export")->isEnabled());
    irq->setCurrentIndex(oldIrq);
    name->setText("LAB-Test");
    page.importFile(path);
    CHECK(name->text()==original && !button("apply")->isEnabled());
    for (auto bad:{QByteArray("{}"),QByteArray(data).replace("d1_mini","other"),
                  QByteArray(data).replace("\"cs\": 4","\"cs\": 999"),
                  QByteArray(data).replace("\"gain\"","\"unknown\"")}) {
        CHECK(file.open(QIODevice::WriteOnly|QIODevice::Truncate));
        CHECK(file.write(bad)==bad.size());
        file.close();
        page.importFile(path);
        CHECK(name->text()==original && !button("apply")->isEnabled());
        try {config::load(path);return 2;} catch (const std::exception &) {}
    }
    name->setText("LAB-Test");
    ready->click();
    CHECK(click("apply") && !ready->isChecked());
    CHECK(button("primary")->isEnabled() && !button("reboot")->isEnabled());
    if (hardware) QTimer::singleShot(0,&page,[]{
        if (auto prompt=qobject_cast<QMessageBox*>(QApplication::activeModalWidget()))
            if (prompt->text().endsWith("Заменить RAM и форму сохранёнными параметрами?"))
                prompt->button(QMessageBox::Yes)->click();
    });
    CHECK(click("reload") && ready->isChecked());
    CHECK(name->text()==original && summary==label("summary"));
    if (!hardware) {
        ready->click();
        auto poll=page.findChild<QSpinBox*>("pollMs");
        CHECK(poll && poll->value()==250 && data.contains("interval_10ms"));
        poll->setValue(350);
        name->setText("SIM-Saved");
        irq->setCurrentIndex(irq->findData(255));
        CHECK(click("apply") && click("primary"));
        CHECK(label("state").contains("перезапуск"));
        CHECK(click("reboot") && poll->value()==350 && !ready->isChecked() && label("note").contains("IRQ Выкл."));
        CHECK(click("defaults") && name->text()==original);
        CHECK(click("primary") && click("reboot") && click("read"));
        CHECK(name->text()==original && !button("primary")->isEnabled());
        config::Session session;
        auto stale=session.run(true,config::Op::Read,{},{});
        auto draft=stale.values;
        draft.gain=1;
        session.run(true,config::Op::Apply,stale,draft);
        try {session.run(true,config::Op::Save,stale,stale.values);return 3;}
        catch (const std::exception &) {}
        page.setSimulation(false);
        CHECK(!name->isEnabled() && !label("passport").contains("SIM-0001"));
    }
}
