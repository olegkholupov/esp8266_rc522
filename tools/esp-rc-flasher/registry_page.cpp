#include "registry_page.h"
#include "registry.h"
#include "inspection.h"
#include <QComboBox>
#include <QDateEdit>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFile>
#include <QSet>
#include <memory>
#include <QFormLayout>
#include <QHeaderView>
#include <QJsonArray>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QStandardItemModel>
#include <QTableView>
#include <QThread>
#include <QVBoxLayout>

namespace {
void buttons(QDialog &box,QFormLayout *form) {
    auto b=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);
    form->addRow(b);
    QObject::connect(b,&QDialogButtonBox::accepted,&box,&QDialog::accept);
    QObject::connect(b,&QDialogButtonBox::rejected,&box,&QDialog::reject);
}
QString text(const QJsonObject &o,QString key) {return o.value(key).toString();}
}

RegistryPage::RegistryPage() {
    auto col=new QVBoxLayout(this);
    auto title=new QLabel("Эталоны ОТК · Self-Test 0x82");
    title->setObjectName("title");
    col->addWidget(title);
    status=new QLabel;
    status->setTextFormat(Qt::PlainText);
    status->setWordWrap(true);
    col->addWidget(status);
    auto actions=new QHBoxLayout;
    auto button=[&](QString label,auto fn) {
        auto b=new QPushButton(label);
        actions->addWidget(b);
        connect(b,&QPushButton::clicked,this,fn);
    };
    button("Обновить",[this]{refresh(selected());});
    button("Замер",[this]{capture(false);});
    button("Серия 10 × 2",[this]{capture(true);});
    button("Подготовить решение…",[this]{exportRequest();});
    button("Импорт подписи…",[this]{install();});
    col->addLayout(actions);
    table=new QTableView;
    model=new QStandardItemModel(table);
    model->setHorizontalHeaderLabels({"Эталон","Версия","Состояние","Модули","Серии","Партия"});
    table->setModel(model);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->verticalHeader()->hide();
    table->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    table->horizontalHeader()->setSectionResizeMode(0,QHeaderView::Stretch);
    col->addWidget(table,3);
    details=new QPlainTextEdit;
    details->setReadOnly(true);
    details->setPlaceholderText("Выберите эталон или выполните первый замер без карты.");
    col->addWidget(details,2);
    auto hint=new QLabel("Замер не засчитывается в квалификацию. Для утверждения нужны 3 исходных модуля и 2 контрольных, по 3 включения питания. Решение подписывает ответственный за качество на отдельном ПК.");
    hint->setObjectName("note");
    hint->setWordWrap(true);
    col->addWidget(hint);
    connect(table->selectionModel(),&QItemSelectionModel::currentRowChanged,this,[this]{display();});
}
RegistryPage::~RegistryPage() {
    if (worker) {worker->wait();delete worker;}
}
void RegistryPage::setMode(bool sim,QString selectedPort) {
    simulation=sim;
    port=sim ? QString{} : selectedPort;
    refresh();
}
QString RegistryPage::selected() const {
    return model->index(table->currentIndex().row(),0).data().toString();
}
void RegistryPage::refresh(QString id) {
    model->removeRows(0,model->rowCount());
    details->clear();
    status->setText(simulation ? "Симулятор · изолированный реестр без допуска" :
                    "Рабочий реестр · "+(port.isEmpty() ? QString("порт не выбран") : port));
    try {
        otk::Registry db(simulation);
        int row=0;
        for (auto k:db.ids()) {
            QStringList cells{k,"—","UNTRUSTED","—","—","—"};
            try {
                auto c=db.read(k);
                auto decision=db.decision(k);
                auto state=text(c,"state");
                if (state=="APPROVED" && QDate::fromString(text(decision,"until"),Qt::ISODate)<QDate::currentDate())
                    state="EXPIRED";
                QSet<QString> modules;
                auto cycles=c["cycles"].toArray();
                for (auto item:cycles) modules.insert(item.toObject()["module"].toString());
                cells={k,QString::number(c["revision"].toInt()),state,QString("%1 / 5").arg(modules.size()),
                       QString("%1 / 15").arg(cycles.size()),text(c,"lot")};
            } catch (const std::exception &) {}
            QList<QStandardItem*> items;
            for (auto cell:cells) items<<new QStandardItem(cell);
            items[2]->setForeground(QColor(cells[2]=="APPROVED" ? "#087554" : "#975409"));
            if (id==k) row=model->rowCount();
            model->appendRow(items);
        }
        if (model->rowCount()) table->selectRow(row);
    } catch (const std::exception &e) {status->setText(QString::fromUtf8(e.what()));}
}
void RegistryPage::display() {
    if (selected().isEmpty()) return;
    try {
        otk::Registry db(simulation);
        auto c=db.read(selected());
        auto body=db.decision(selected());
        QStringList lines={QString("Поставщик %1   ·   Плата %2   ·   Маркировка %3   ·   SPI %4 МГц")
              .arg(text(c,"supplier"),text(c,"board"),text(c,"marking")).arg(c["spiMHz"].toInt()),
              "SHA-256  "+text(c,"sha256")};
        if (!body.isEmpty()) lines<<text(body,"reviewer")+" · "+text(body,"reason")+" · до "+text(body,"until");
        auto hex=text(c,"signatureHex").toUpper();
        for (int i=0;i<hex.size();i+=32)
            lines<<QString::fromLatin1(QByteArray::fromHex(hex.mid(i,32).toLatin1()).toHex(' ').toUpper());
        auto cycles=c["cycles"].toArray();
        if (c.contains("preview")) cycles.prepend(c["preview"]);
        if (c.contains("failure")) cycles.append(c["failure"]);
        for (auto v:cycles) {
            auto a=v.toObject();
            lines<<QString("%1  %2  %3  %4  %5  %6/10  %7")
                .arg(text(a,"started"),text(a,"module"),text(a,"serial"),text(a,"operator"),
                     a["powerConfirmed"].toBool()?"Серия":"Замер")
                .arg(a["samples"].toArray().size()).arg(text(a,"error"));
        }
        lines<<db.path(selected());
        details->setPlainText(lines.join("\n"));
    } catch (const std::exception &e) {details->setPlainText(QString::fromUtf8(e.what()));}
}
void RegistryPage::capture(bool cold) {
    if (!simulation && !InspectionRunner::validPort(port)) {status->setText("Сначала выберите порт");return;}
    try {
        otk::Registry db(simulation);
        QJsonObject ref;
        if (!selected().isEmpty()) ref=db.read(selected());
        QDialog dlg(this);
        dlg.setWindowTitle(cold ? "Квалификационная серия" : "Предварительный замер");
        auto form=new QFormLayout(&dlg);
        auto number=new QSpinBox;
        number->setRange(1,99999);
        number->setValue(ref["revision"].toInt(1));
        form->addRow("Версия",number);
        QMap<QString,QLineEdit*> fields;
        auto field=[&](QString key,QString label) {
            auto edit=new QLineEdit(text(ref,key));
            edit->setMinimumWidth(300);
            fields.insert(key,edit);
            form->addRow(label,edit);
        };
        field("id","ID эталона");
        field("supplier","Поставщик");
        field("lot","Партия модулей");
        field("board","Ревизия платы RC522");
        field("marking","Маркировка чипа");
        field("module","Инвентарный ID модуля");
        field("operator","Инженер");
        form->addRow(new QLabel("Для нового эталона задайте новый ID. Уберите карту."));
        buttons(dlg,form);
        if (!dlg.exec()) return;
        QJsonObject meta{{"revision",number->value()}};
        for (auto i=fields.begin();i!=fields.end();++i) meta[i.key()]=i.value()->text().trimmed();
        auto id=text(meta,"id");
        QString report;
        if (cold && !simulation) {
            if (QMessageBox::question(this,"Подтверждение питания",
                "Подтверждаете полное отключение и повторную подачу питания перед этой серией?",
                QMessageBox::Yes|QMessageBox::No,QMessageBox::No)!=QMessageBox::Yes) return;
            if (QFile::exists(db.path(id))) {
                int n=0;
                for (auto v:db.read(id)["cycles"].toArray()) if (v.toObject()["module"]==meta["module"]) n++;
                if (n==2) {
                    report=QFileDialog::getOpenFileName(this,"Стандартный протокол образца",{},"JSON (*.json)");
                    if (report.isEmpty()) return;
                }
            }
        }
        auto error=std::make_shared<QString>();
        worker=QThread::create([db,meta,p=port,report,cold,error]() mutable {
            try {db.collect(meta,p,report,cold);}
            catch (const std::exception &e) {*error=QString::fromUtf8(e.what());}
        });
        setEnabled(false);
        status->setText("Self-Test · выполняется 10 пар измерений");
        if (activity) activity(true,status->text());
        connect(worker,&QThread::finished,this,[this,error,id]{
            worker->wait();
            worker->deleteLater();
            worker=nullptr;
            setEnabled(true);
            refresh(id);
            status->setText(error->isEmpty() ? "Серия сохранена · "+id : *error);
            if (activity) activity(false,status->text());
        });
        worker->start();
    } catch (const std::exception &e) {status->setText(QString::fromUtf8(e.what()));}
}
void RegistryPage::exportRequest() {
    if (selected().isEmpty()) {status->setText("Выберите эталон");return;}
    QDialog dlg(this);
    dlg.setWindowTitle("Подготовка решения для подписи");
    auto form=new QFormLayout(&dlg);
    auto action=new QComboBox;
    action->addItems({"APPROVED","SUSPENDED","REVOKED"});
    auto who=new QLineEdit;
    auto reason=new QLineEdit;
    auto until=new QDateEdit(QDate::currentDate().addYears(1));
    until->setCalendarPopup(true);
    form->addRow("Решение",action);
    form->addRow("Ответственный",who);
    form->addRow("Основание",reason);
    form->addRow("Пересмотр до",until);
    buttons(dlg,form);
    if (!dlg.exec()) return;
    auto file=QFileDialog::getSaveFileName(this,"Новый файл решения",selected()+".json","JSON (*.json)");
    if (file.isEmpty()) return;
    try {
        otk::Registry(simulation).request(selected(),action->currentText(),who->text(),reason->text(),until->date(),file);
        status->setText("Для подписи на отдельном ПК · "+file);
    } catch (const std::exception &e) {status->setText(QString::fromUtf8(e.what()));}
}
void RegistryPage::install() {
    auto file=QFileDialog::getOpenFileName(this,"Решение JSON с файлом .sig рядом",{},"JSON (*.json)");
    if (file.isEmpty()) return;
    try {refresh(otk::Registry(simulation).install(file));}
    catch (const std::exception &e) {status->setText(QString::fromUtf8(e.what()));}
}
