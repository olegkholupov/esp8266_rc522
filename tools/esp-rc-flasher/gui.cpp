#include "inspection.h"
#include "inspection_table.h"
#include "loader.h"
#include "editor.h"
#include "lab_page.h"
#include "registry_page.h"
#include <QFileDialog>
#include <QComboBox>
#include <QInputDialog>
#include <QMessageBox>
#include <stdexcept>
#include <QProgressBar>
#include <QDateTime>
#include <QApplication>
#include <QTime>
#include <QPlainTextEdit>
#include <QStackedWidget>
#include <QListView>
#include <QStandardItemModel>
#include <QCheckBox>
#include <QCloseEvent>
#include <QDesktopServices>
#include <QDir>
#include <QGridLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSettings>
#include <QTemporaryDir>
#include <QThread>
#include <QTimer>
#include <QSerialPortInfo>
#include <QMenu>
#include <QTabWidget>
#include <QUrl>
#include <QVBoxLayout>

class Window final : public QWidget {
    QStackedWidget *pages=new QStackedWidget;
    QListView *navigation=new QListView;
    QStandardItemModel *sections=new QStandardItemModel(this);
    QPlainTextEdit *log=new QPlainTextEdit;
    QLabel *session=new QLabel("USB Serial · ожидание запуска");
    QLabel *snapshot=new QLabel("Данные появятся после запуска ОТК");
    QLabel *facts[3]{};
    QString lastEntry;
    LabPage *lab=new LabPage;
    RegistryPage *registry=new RegistryPage;
    Editor *editor=new Editor;
    QThread *romThread=nullptr;
    QList<QPushButton *> romButtons;
    QThread thread;
    InspectionRunner *runner=nullptr;
    QLineEdit *classic=new QLineEdit, *ntag=new QLineEdit;
    QString selectedPort;
    QPushButton *choosePort=new QPushButton("Выбрать порт…");
    QCheckBox *sim=new QCheckBox("Симулятор");
    QPushButton *start=new QPushButton("Начать проверку");
    QPushButton *stop=new QPushButton("Остановить");
    QLabel *status=new QLabel("Готов к проверке");
    QLabel *detail=new QLabel("Выберите порт ридера и запустите проверку.");
    QTableView *table=new QTableView;
    InspectionModel *model=new InspectionModel(this);
    QComboBox *profile=new QComboBox;
    QLineEdit *operatorId=new QLineEdit;
    QPushButton *station=new QPushButton("Стенд…");
    QString fixture;
    void resetPlan() {
        auto key=profile->currentData().toString();
        QJsonArray rows;
        if (key=="legacy") {
            for (auto label:{"Связь","Плата","Радиомодуль","Classic · чтение","Classic · запись","NTAG · чтение","NTAG · запись"})
                rows.append(QJsonObject{{"status","WAIT"},{"title",label}});
        } else rows=otk::planRows(key);
        model->update(rows);
        for (int i=0;i<rows.size();i++) table->showRow(i);
        table->scrollToTop();
    }
    bool closing=false, self=false;
    QTemporaryDir tmp;
    QString root;
    void closeEvent(QCloseEvent *event) override {
        if (registry->busy()) {closing=true;event->ignore();return;}
        if (lab->busy()) {
            closing=true;
            lab->stop();
            event->ignore();
        } else if (editor->busy()) {
            closing=true;
            event->ignore();
        } else if (romThread) {
            closing=true;
            romThread->requestInterruption();
            event->ignore();
        } else if (runner) {
            closing=true;
            cancel();
            event->ignore();
        }
    }
    void cancel() {
        if (runner) runner->cancel();
        stop->setEnabled(false);
        status->setText("Остановка после безопасного завершения");
    }
    void record(int row,const QString &state,const QString &message) {
        const auto entry=state+"   "+message;
        if (entry!=lastEntry)
            log->appendPlainText(QTime::currentTime().toString("HH:mm:ss   ")+entry);
        lastEntry=entry;
        if (state=="START") {
            snapshot->setText((sim->isChecked() ? "Симулятор · " : "Порт · ")+message);
            for (auto fact:facts) fact->setText("—");
            session->setText(snapshot->text());
        }
        if (state=="OK" && row>=0 && row<3) facts[row]->setText(message);
        if (row<0) session->setText(state=="WAIT" ? message : "ОТК · "+state);
    }
    void begin() {
        Settings s{classic->text().trimmed().toUpper(),ntag->text().trimmed().toUpper(),
                   root,sim->isChecked(),false};
        if (!s.simulation) {
            s.port=selectedPort;
            if (s.port.isEmpty()) {detail->setText("Сначала выберите порт ридера");return;}
        }
        s.profile=profile->currentData().toString();
        s.stationFile=fixture;
        s.operatorName=operatorId->text().trimmed();
        s.confirm=[this](QString prompt){
            bool yes=false;
            QMetaObject::invokeMethod(this,[&]{
                if (!closing) yes=QMessageBox::question(this,"ОТК · подтверждение",prompt,
                    QMessageBox::Yes|QMessageBox::No,QMessageBox::No)==QMessageBox::Yes;
            },Qt::BlockingQueuedConnection);
            return yes;
        };
        if (!s.simulation && s.profile!="quick" && s.profile!="legacy" && fixture.isEmpty()) {
            detail->setText("Укажите профиль стенда с SHA-256 эталонов кнопкой «Стенд…»");
            return;
        }
        if (!InspectionRunner::valid(s)) {
            detail->setText("Нужны UID Classic (8 цифр HEX) и NTAG216 (14 цифр HEX, начало 04).");
            return;
        }
        if (!s.simulation) {
            QSettings cfg;
            cfg.setValue("station",fixture);
            cfg.setValue("operator",s.operatorName);
            cfg.setValue("classic",s.classic);
            cfg.setValue("ntag",s.ntag);
        }
        for (auto *w : QList<QWidget*>{start,sim,classic,ntag,profile,operatorId,station,choosePort}) w->setEnabled(false);
        stop->setEnabled(true);
        resetPlan();
        status->setText(s.simulation ? "Симуляция" : "Подключение · "+s.port);
        session->setText(status->text());
        updateRomButtons(false);
        editor->setEnabled(false);
        registry->setEnabled(false); lab->setEnabled(false);
        runner=new InspectionRunner(s);
        runner->moveToThread(&thread);
        connect(&thread,&QThread::started,runner,&InspectionRunner::run);
        connect(runner,&InspectionRunner::updated,this,[this](QJsonObject report) {
            int row=model->update(report["steps"].toArray());
            if (row>=0) {
                table->showRow(row);
                table->scrollTo(model->index(row,0),QAbstractItemView::EnsureVisible);
                status->setText(QString("%1   ·   %2 / %3   ·   %4").arg(report["serial"].toString())
                    .arg(row+1).arg(model->rowCount()).arg(model->index(row,1).data().toString()));
            }
            if (report.contains("serial")) facts[0]->setText(report["serial"].toString()+" · ESP "+report["chip"].toString());
            if (report.contains("firmware")) facts[1]->setText("D1 mini · FW "+report["firmware"].toString());
            if (report.contains("versionReg")) facts[2]->setText("VersionReg 0x"+report["versionReg"].toString());
        });
        connect(runner,&InspectionRunner::progress,this,[this](int i,QString state,QString msg) {
            record(i,state,msg);
            if (state=="START") {
                resetPlan();
                status->setText("Проверка · "+msg);
            }
            if (profile->currentData()=="legacy" && i>=0 && i<7) model->legacy(i,state,msg);
            if (i<0 && state=="WAIT" && stop->isEnabled())
                status->setText("Ожидание");
            if (i<0 && state!="WAIT") {
                if (state=="REVIEW") status->setText("Требует проверки · без допуска");
                else if (state=="INCOMPLETE") status->setText("Не завершено · без допуска");
                else if (state=="QUICK" || state=="PILOT") status->setText("Проверено · без допуска");
                else if (state=="PASS" && profile->currentData()=="legacy") status->setText("Legacy · цикл завершён");
                else if (state=="PASS") status->setText("Годен · отключите ридер");
                else if (state=="SIMULATED") status->setText("Симуляция завершена · без допуска");
                else if (state=="RECOVERY") status->setText("Требуется восстановление эталона");
                else status->setText("Проверка не пройдена");
            }
            if (i<0 && state!="WAIT" && state!="FAIL") table->scrollToTop();
            detail->setText(msg);
        });
        connect(runner,&InspectionRunner::finished,this,[this](bool ok) {
            runner=nullptr;
            profile->setEnabled(true); operatorId->setEnabled(true); station->setEnabled(true);
            editor->setEnabled(true);
            registry->setEnabled(true); lab->setEnabled(true);
            updateRomButtons(!sim->isChecked());
            thread.quit();
            thread.wait();
            start->setEnabled(true);
            sim->setEnabled(true); choosePort->setEnabled(!sim->isChecked());
            classic->setEnabled(!sim->isChecked());
            ntag->setEnabled(!sim->isChecked());
            stop->setEnabled(false);
            if (self) {
                for (int page:{2,3,4}) {
                    selectPage(page);
                    ok=ok && pages->currentIndex()==page && !romButtons[page-2]->isEnabled();
                }
                selectPage(5);
                ok=ok && pages->currentWidget()==editor && editor->isEnabled();
                selectPage(0);
                ok=ok && pages->currentIndex()==0 && facts[2]->text().contains("VersionReg")
                    && log->toPlainText().contains("SIMULATED");
                selectPage(1);
                ok=ok && pages->currentIndex()==1;
                if (qApp->arguments().contains("--preview")) {
                    ok=grab().save("otk-preview.png") && ok;
                    selectPage(5);
                    editor->activity=[this,ok](bool busy,QString text){
                        if (busy) return;
                        session->setText("Симулятор · NPART");
                        record(7,"NPART",text);
                        QTimer::singleShot(0,this,[this,ok]{
                            bool loaded=editor->findChild<QLabel*>("passport")->text().contains("SIM-0001");
                            if (!ok || !loaded || !grab().save("npart-preview.png")) {
                                QCoreApplication::exit(1);
                                return;
                            }
                            previewLab();
                        });
                    };
                    editor->findChild<QPushButton*>("read")->click();
                } else QCoreApplication::exit(ok ? 0 : 1);
            }
            else if (closing) close();
            else if (status->text().startsWith("Остановка")) status->setText("Остановлено");
        });
        connect(&thread,&QThread::finished,runner,&QObject::deleteLater);
        thread.start();
    }
    void previewLab() {
        selectPage(6);
        auto toggle=lab->findChild<QPushButton*>("primary");
        auto test=lab->findChild<QPushButton*>("selfTest");
        auto activity=lab->activity;
        lab->activity=[this,activity,test,toggle,step=0,passed=false](bool active,QString text) mutable {
            activity(active,text);
            if (!active) {
                QCoreApplication::exit(passed ? 0 : 1);
                return;
            }
            if (step++==0) return;
            if (step==2) {
                QTimer::singleShot(0,test,&QPushButton::click);
                return;
            }
            auto textOut=lab->findChild<QPlainTextEdit*>("result")->toPlainText();
            if (step==3) {
                passed=textOut.contains("PASS") && !start->isEnabled() && !editor->isEnabled()
                    && grab().save("lab-preview.png");
                lab->findChild<QTabWidget*>()->setCurrentIndex(1);
                QTimer::singleShot(0,lab->findChild<QPushButton*>("status"),&QPushButton::click);
                return;
            }
            passed=passed && textOut.contains("TX1") && grab().save("lab-control-preview.png");
            selectPage(7);
            passed=passed && grab().save("registry-preview.png");
            selectPage(6);
            QTimer::singleShot(0,toggle,&QPushButton::click);
        };
        toggle->click();
    }
    void selectPage(int index) {
        navigation->setCurrentIndex(sections->index(index,0));
    }
    void updateRomButtons(bool enabled) {
        for (auto button:romButtons) button->setEnabled(enabled);
    }
    QWidget *romPage(bool backup,bool firmware=false) {
        auto page=new QWidget;
        auto layout=new QVBoxLayout(page);
        layout->setSpacing(18);
        auto title=new QLabel(firmware ? "Установка и восстановление" : backup ? "Резервная копия Flash" : "Диагностика ESP8266");
        title->setObjectName("title");
        layout->addWidget(title);
        auto hint=new QLabel("Выберите порт D1 mini. Вход в ROM и выход из него перезапустят ESP8266. "
            "Операция доступна при выключенном симуляторе.");
        hint->setWordWrap(true);
        layout->addWidget(hint);
        auto action=new QComboBox;
        action->addItem("Проверить установленную прошивку",int(esp::Action::Verify));
        action->addItem("Сравнить Flash с полной копией",int(esp::Action::Compare));
        action->addItem("Обновить приложение",int(esp::Action::Update));
        action->addItem("Установить на пустой чип",int(esp::Action::Install));
        action->addItem("Восстановить Flash из полной копии",int(esp::Action::Restore));
        layout->addWidget(action);
        action->setVisible(firmware);
        if (backup || firmware) {
            auto warning=new QLabel("Полный образ может содержать секреты. Выберите новый файл в защищённом каталоге.");
            warning->setWordWrap(true);
            layout->addWidget(warning);
        }
        auto result=new QLabel;
        result->setTextFormat(Qt::PlainText);
        result->setTextInteractionFlags(Qt::TextSelectableByMouse);
        result->setWordWrap(true);
        layout->addWidget(result);
        auto bar=new QProgressBar;
        bar->setVisible(backup || firmware);
        layout->addWidget(bar);
        layout->addStretch();
        auto buttons=new QHBoxLayout;
        auto run=new QPushButton(firmware ? "Выбрать файл…" : backup ? "Сохранить образ…" : "Прочитать паспорт");
        run->setObjectName("primary");
        romButtons<<run;
        buttons->addWidget(run);
        auto abort=new QPushButton("Отменить");
        abort->setEnabled(false);
        buttons->addWidget(abort);
        buttons->addStretch();
        layout->addLayout(buttons);
        connect(abort,&QPushButton::clicked,this,[this]{ if (romThread) romThread->requestInterruption(); });
        connect(run,&QPushButton::clicked,this,[=,this]{
            const QString port=selectedPort;
            if (port.isEmpty()) {result->setText("Сначала выберите порт ридера");return;}
            QString file,source,mac;
            auto mode=firmware ? esp::Action(action->currentData().toInt()) : esp::Action::Read;
            const bool writing=mode==esp::Action::Install || mode==esp::Action::Update || mode==esp::Action::Restore;
            if (firmware) {
                bool full=mode==esp::Action::Restore || mode==esp::Action::Compare;
                source=QFileDialog::getOpenFileName(this,action->currentText(),
                    full ? QString{} : QCoreApplication::applicationDirPath()+"/firmware",
                    full ? "Flash (*.bin)" : "Package (manifest.json)");
                if (source.isEmpty()) return;
            }
            if (backup || writing) {
                file=QFileDialog::getSaveFileName(this,"Новый образ Flash",
                    QDateTime::currentDateTime().toString("'esp8266-'yyyyMMdd-HHmmss'.bin'"),
                    "Flash (*.bin)",nullptr,QFileDialog::DontConfirmOverwrite);
                if (file.isEmpty()) return;
            }
            if (writing) {
                mac=QInputDialog::getText(this,"Подтверждение записи",
                    "Введите MAC из диагностики ESP. После начала записи не отключайте питание.").trimmed();
                if (mac.isEmpty()) return;
                if (QMessageBox::warning(this,action->currentText(),
                    QString("Устройство %1\nИсточник %2\nКопия перед записью %3\nПродолжить?")
                        .arg(mac,source,file),QMessageBox::Yes|QMessageBox::No,QMessageBox::No)!=QMessageBox::Yes)
                    return;
            }
            action->setEnabled(false);
            updateRomButtons(false);
            editor->setEnabled(false);
            registry->setEnabled(false); lab->setEnabled(false);
            abort->setEnabled(true);
            start->setEnabled(false);
            sim->setEnabled(false); choosePort->setEnabled(false);
            bar->setValue(0);
            result->clear();
            session->setText("ROM · подключение");
            romThread=QThread::create([=,this]{
                bool programming=false;
                auto beforeWrite=[this,abort,&programming]{
                    if (QThread::currentThread()->isInterruptionRequested())
                        throw std::runtime_error("Операция отменена");
                    programming=true;
                    QMetaObject::invokeMethod(this,[abort]{abort->setEnabled(false);});
                };
                auto notify=[=,this,&programming](int percent,QString text){
                    QMetaObject::invokeMethod(this,[=,this]{
                        bar->setValue(percent);
                        if (!text.startsWith("Flash ") && !text.startsWith("Write ")) {
                            result->setText(result->text().isEmpty() ? text : result->text()+"\n"+text);
                            record(7,"ROM",text);
                        }
                    });
                    if (!programming && percent<100 && QThread::currentThread()->isInterruptionRequested())
                        throw std::runtime_error("Операция отменена");
                };
                QString end="ROM · выполнено";
                try {
                    esp::flash(port,file,notify,mode,source,mac,beforeWrite);
                } catch (const std::exception &e) {
                    end="ROM · "+QString::fromUtf8(e.what());
                }
                QMetaObject::invokeMethod(this,[this,end]{
                    session->setText(end);
                    record(7,"ROM",end);
                });
            });
            connect(romThread,&QThread::finished,this,[=,this]{
                romThread->wait();
                romThread->deleteLater();
                romThread=nullptr;
                editor->setEnabled(true);
                registry->setEnabled(true); lab->setEnabled(true);
                action->setEnabled(true);
                abort->setEnabled(false);
                start->setEnabled(true);
                sim->setEnabled(true); choosePort->setEnabled(!sim->isChecked());
                updateRomButtons(true);
                if (closing) close();
            });
            romThread->start();
        });
        return page;
    }
    void buildShell(QWidget *inspection) {
        auto outer=new QHBoxLayout(this);
        outer->setContentsMargins(0,0,0,0);
        auto rail=new QWidget;
        rail->setObjectName("rail");
        auto side=new QVBoxLayout(rail);
        side->setContentsMargins(12,24,12,16);
        auto brand=new QLabel("ESP-RC Flasher");
        brand->setObjectName("brand");
        side->addWidget(brand);
        navigation->setModel(sections);
        navigation->setEditTriggers(QAbstractItemView::NoEditTriggers);
        navigation->setFixedWidth(198);
        side->addWidget(navigation,1);
        auto version=new QLabel("v" FLASHER_VERSION "   /   ESP8266");
        version->setObjectName("version");
        side->addWidget(version);
        outer->addWidget(rail);
        auto body=new QVBoxLayout;
        body->setContentsMargins(22,16,22,16);
        session->setTextFormat(Qt::PlainText);
        auto connection=new QHBoxLayout;
        connection->addWidget(session,1);
        connection->addWidget(choosePort);
        connection->addWidget(sim);
        connect(choosePort,&QPushButton::clicked,this,[this]{
            // Enumerate names on request only. Never open a port to classify it.
            QMenu menu(this);
            for (const auto &info:QSerialPortInfo::availablePorts()) {
#ifdef Q_OS_WIN
                auto port=info.portName();
#else
                auto port=info.systemLocation();
#endif
                auto action=menu.addAction(port+"   "+info.description());
                action->setData(port);
            }
            if (menu.isEmpty()) {session->setText("Нет доступных последовательных портов");return;}
            auto picked=menu.exec(choosePort->mapToGlobal(QPoint(0,choosePort->height())));
            if (!picked || picked->data().toString()==selectedPort) return;
            selectedPort=picked->data().toString();
            choosePort->setText(selectedPort+" ▾");
            session->setText("Выбран порт "+selectedPort);
            editor->setPort(selectedPort);
            lab->setPort(selectedPort); registry->setMode(sim->isChecked(),selectedPort);
            resetPlan();
            status->setText("Готов к проверке");
            detail->setText("Порт "+selectedPort+" · подключение при запуске операции");
        });
        body->addLayout(connection);
        outer->addLayout(body,1);
        auto overview=new QWidget;
        auto info=new QVBoxLayout(overview);
        info->setSpacing(16);
        auto heading=new QLabel("Устройство · последний цикл ОТК");
        heading->setObjectName("title");
        info->addWidget(heading);
        info->addWidget(snapshot);
        const QStringList names={"Контроллер и прошивка","Профиль платы","Радиомодуль"};
        for (int i=0;i<3;++i) {
            auto label=new QLabel(names[i]);
            label->setObjectName("note");
            info->addWidget(label);
            facts[i]=new QLabel("—");
            facts[i]->setTextFormat(Qt::PlainText);
            info->addWidget(facts[i]);
        }
        info->addStretch();
        auto open=new QPushButton("Перейти к ОТК");
        connect(open,&QPushButton::clicked,this,[this]{ selectPage(1); });
        info->addWidget(open,0,Qt::AlignLeft);
        pages->addWidget(overview);
        pages->addWidget(inspection);
        pages->addWidget(romPage(false));
        pages->addWidget(romPage(true));
        pages->addWidget(romPage(false,true));
        pages->addWidget(editor);
        pages->addWidget(lab);
        pages->addWidget(registry);
        registry->activity=[this](bool busy,QString text){
            lab->setEnabled(!busy);
            editor->setEnabled(!busy);
            start->setEnabled(!busy);
            sim->setEnabled(!busy);
            choosePort->setEnabled(!busy && !sim->isChecked());
            updateRomButtons(!busy && !sim->isChecked());
            session->setText(text);
            record(7,"REF",text);
            if (!busy && closing) close();
        };
        lab->activity=[this](bool active,QString text){
            registry->setEnabled(!active); editor->setEnabled(!active);
            start->setEnabled(!active);
            sim->setEnabled(!active); choosePort->setEnabled(!active && !sim->isChecked());
            updateRomButtons(!active && !sim->isChecked());
            session->setText(active ? "RC522 Lab · инженерный режим" : "RC522 Lab · сессия закрыта");
            record(7,"LAB",text);
            if (!active && closing) close();
        };
        editor->activity=[this](bool busy,QString text){
            registry->setEnabled(!busy); lab->setEnabled(!busy);
            start->setEnabled(!busy);
            sim->setEnabled(!busy); choosePort->setEnabled(!busy && !sim->isChecked());
            updateRomButtons(!busy && !sim->isChecked());
            session->setText(busy ? "NPART · обмен" : "NPART · "+text);
            record(7,"NPART",text);
            if (!busy && closing) close();
        };
        const QStringList titles={"Устройство","ОТК","Диагностика ESP","Flash","Прошивка","Конфигурация","RC522 Lab","Эталоны ОТК"};
        for (const auto &name:titles) {
            auto item=new QStandardItem(name);
            if (sections->rowCount()>=pages->count()) {
                item->setEnabled(false);
                item->setToolTip("Запланировано в следующих версиях");
            }
            sections->appendRow(item);
        }
        connect(navigation->selectionModel(),&QItemSelectionModel::currentChanged,this,
            [this](const QModelIndex &index){ pages->setCurrentIndex(index.row());
                if (index.row()==7) registry->setMode(sim->isChecked(),selectedPort); });
        selectPage(1);
        body->addWidget(pages,1);
        auto tools=new QHBoxLayout;
        tools->addWidget(new QLabel("Журнал операций"));
        tools->addStretch();
        auto clear=new QPushButton("Очистить");
        tools->addWidget(clear);
        body->addLayout(tools);
        log->setReadOnly(true);
        log->setMaximumBlockCount(500);
        log->setFixedHeight(100);
        body->addWidget(log);
        connect(clear,&QPushButton::clicked,this,[this]{ log->clear(); lastEntry.clear(); });
    }
public:
    Window(bool simulate,bool test) : self(test), root(test ? tmp.path() : InspectionRunner::dataPath()) {
        setWindowTitle("ESP-RC Flasher");
        resize(1140,820);
        setStyleSheet("QWidget{background:#f4f7fb;color:#142c46;font:15px 'Segoe UI';}"
          "QLabel#title{font-size:27px;font-weight:600;} QLabel#status{font-size:21px;font-weight:600;color:#164b91;}"
          "QLineEdit,QPushButton{padding:9px 14px;border:1px solid #c8d6e5;border-radius:6px;background:white;}"
          "QPushButton#primary{background:#1859ae;color:white;} QPushButton:disabled,QPushButton#primary:disabled{background:#e5eaf0;color:#6b798b;}"
          "#rail,QListView{background:#122c46;color:#edf5ff;border:none;}"
          "QLabel#brand,QLabel#version{background:transparent;color:white;padding:10px;}"
          "QLabel#brand{font-size:21px;font-weight:600;}"
          "QListView::item{padding:12px;} QListView::item:selected{background:#1859ae;}"
          "QListView::item:disabled{color:#91a9be;}"
          "QPlainTextEdit{background:white;border:1px solid #c8d6e5;font:13px Consolas;}"
          "QLabel#note{color:#425a73;font-size:13px;}");
        auto inspection=new QWidget;
        buildShell(inspection);
        auto layout=new QVBoxLayout(inspection);
        layout->setContentsMargins(0,6,0,6);
        layout->setSpacing(7);
        auto header=new QHBoxLayout;
        auto title=new QLabel("ОТК считывателей");
        title->setObjectName("title");
        header->addWidget(title);
        header->addStretch();
        for (QString key:{"Standard","Quick","Extended","Legacy"}) profile->addItem(key,key.toLower());
        header->addWidget(profile);
        operatorId->setPlaceholderText("Оператор");
        operatorId->setMaximumWidth(185);
        header->addWidget(operatorId);
        header->addWidget(station);
        connect(station,&QPushButton::clicked,this,[this]{
            auto path=QFileDialog::getOpenFileName(this,"Профиль стенда",fixture,"JSON (*.json)");
            if (path.isEmpty()) return;
            try {
                auto obj=otk::loadObject(path);
                fixture=path;
                classic->setText(obj["classic"].toString());
                ntag->setText(obj["ntag"].toString());
                station->setToolTip(path);
                detail->setText(path);
            } catch (const std::exception &e) {detail->setText(QString::fromUtf8(e.what()));}
        });
        layout->addLayout(header);
        auto config=new QHBoxLayout;
        QSettings cfg;
        if (!test) {
            fixture=cfg.value("station").toString();
            station->setToolTip(fixture);
            operatorId->setText(cfg.value("operator").toString());
            classic->setText(cfg.value("classic").toString());
            ntag->setText(cfg.value("ntag").toString());
        }
        classic->setPlaceholderText("UID Classic 1K");
        ntag->setPlaceholderText("UID NTAG216");
        config->addWidget(new QLabel("Эталоны"));
        config->addWidget(classic);
        config->addWidget(ntag);

        layout->addLayout(config);
        auto note=new QLabel("Тест с записью и восстановлением · Classic 1K, блок 4 · NTAG216, страница 14. Используйте выделенные метки.");
        note->setWordWrap(true);
        note->setObjectName("note");
        layout->addWidget(note);
        status->setObjectName("status");
        layout->addWidget(status);
        detail->setWordWrap(true);
        detail->setTextFormat(Qt::PlainText);
        detail->setMinimumHeight(44);
        layout->addWidget(detail);
        table->setModel(model);
        table->setEditTriggers(QAbstractItemView::NoEditTriggers);
        table->setSelectionBehavior(QAbstractItemView::SelectRows);
        table->verticalHeader()->hide();
        table->verticalHeader()->setDefaultSectionSize(28);
        table->horizontalHeader()->setSectionResizeMode(2,QHeaderView::Stretch);
        table->setColumnWidth(0,125);
        table->setColumnWidth(1,240);
        table->setShowGrid(false);
        table->setAlternatingRowColors(true);
        layout->addWidget(table,1);
        connect(table,&QTableView::clicked,this,[this](QModelIndex i){
            if (i.column()==1 && model->first(i.row())) {
                for (int j=i.row()+1;j<model->rowCount() && !model->first(j);++j)
                    table->setRowHidden(j,!table->isRowHidden(j));
            }
            if (!runner) detail->setText(i.data(Qt::ToolTipRole).toString().replace('\n'," · "));
        });
        connect(profile,&QComboBox::currentIndexChanged,this,[this]{resetPlan();});
        resetPlan();
        auto bar=new QHBoxLayout;
        auto reports=new QPushButton("Открыть отчёты");
        bar->addWidget(reports);
        auto history=new QPushButton("История");
        bar->addWidget(history);
        connect(history,&QPushButton::clicked,this,[this]{showHistory(this,root+(sim->isChecked()?"/simulation":""));});
        bar->addStretch();
        bar->addWidget(stop);
        bar->addWidget(start);
        start->setObjectName("primary");
        stop->setEnabled(false);
        layout->addLayout(bar);
        connect(reports,&QPushButton::clicked,this,[this]{
            QDir().mkpath(root);
            QDesktopServices::openUrl(QUrl::fromLocalFile(root));
        });
        connect(sim,&QCheckBox::toggled,this,[this](bool on) {
            choosePort->setEnabled(!on);
            lab->setSimulation(on); registry->setMode(on,selectedPort);
            editor->setSimulation(on);
            session->setText(on ? "Симулятор" : "USB Serial · ожидание запуска");
            updateRomButtons(!on);
            classic->setEnabled(!on); ntag->setEnabled(!on);
        });
        connect(start,&QPushButton::clicked,this,&Window::begin);
        connect(stop,&QPushButton::clicked,this,&Window::cancel);
        sim->setChecked(simulate || test);
        if (test) QTimer::singleShot(0,this,&Window::begin);
    }
};

int main(int argc,char **argv) {
    QApplication app(argc,argv);
    app.setOrganizationName("RFID");
    // Keep the existing QSettings namespace for reference UIDs.
    app.setApplicationName("OTK");
    app.setApplicationDisplayName("ESP-RC Flasher");
    app.setApplicationVersion(FLASHER_VERSION);
    Window w(app.arguments().contains("--simulate"),app.arguments().contains("--self-test"));
    w.show();
    return app.exec();
}
