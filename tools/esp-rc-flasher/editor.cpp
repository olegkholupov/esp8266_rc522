#include "editor.h"
#include <QCheckBox>
#include <QComboBox>
#include <QFileDialog>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QRegularExpressionValidator>
#include <QSpinBox>
#include <QThread>
#include <QVBoxLayout>
#include <cstring>

using namespace config;

static QString pin(int n) { return n==255 ? "Выкл." : QString("GPIO%1").arg(n); }
static QLabel *label(QString text,QString id={}) {
    auto l=new QLabel(text);
    l->setObjectName(id);
    l->setTextFormat(Qt::PlainText);
    l->setWordWrap(true);
    l->setTextInteractionFlags(Qt::TextSelectableByMouse);
    return l;
}

Editor::Editor() {
    setObjectName("editor");
    setStyleSheet("QWidget#editor QComboBox,QWidget#editor QSpinBox{padding:7px;background:white;"
        "border:1px solid #c8d6e5;border-radius:5px;} QLabel#passport{background:#e5effb;"
        "padding:13px;border-radius:7px;color:#14385f;} QLabel#summary{font-weight:600;}");
    auto layout=new QVBoxLayout(this);
    layout->setContentsMargins(0,6,0,6);
    auto top=new QHBoxLayout;
    auto title=label("Конфигурация NPART","title");
    title->setWordWrap(false);
    top->addWidget(title);
    top->addStretch();
    auto read=new QPushButton("Прочитать устройство");
    read->setObjectName("read");
    details=new QPushButton("Паспорт…");
    details->setObjectName("details");
    top->addWidget(details);
    top->addWidget(read);
    connect(details,&QPushButton::clicked,this,[this]{
        QDialog dialog(this);
        dialog.setWindowTitle("Заводской паспорт");
        auto layout=new QVBoxLayout(&dialog);
        auto &f=current.factory;
        auto &id=f.identity;
        auto &v=f.defaults;
        layout->addWidget(label(current.state.valid_mask&1 ? "Factory" : "Резервный профиль BSP","title"));
        auto form=new QFormLayout;
        auto row=[&](QString key,QString value){
            auto field=label(value.isEmpty() ? "—" : value);
            field->setWordWrap(false);
            form->addRow(key,field);
        };
        row("Серийный номер",id.serial);
        row("Модель",id.model);
        row("Ревизия",id.revision);
        row("Партия",id.batch);
        row("Дата",id.date);
        row("Плата",QString("D1 mini · ID %1").arg(f.board_lo+256*f.board_hi));
        row("Профиль",f.profile);
        layout->addLayout(form);
        layout->addWidget(label("Заводские настройки","summary"));
        layout->addWidget(label(QString("%1   ·   CPU %2 МГц   ·   SPI %3 МГц").arg(v.name).arg(v.cpu_mhz).arg(v.spi_mhz)));
        layout->addWidget(label(QString("RxGain %1   ·   Тайм-аут %2 мс").arg(v.gain==255 ? "Авто" : QString::number(v.gain)).arg(v.timeout_ms)));
        layout->addWidget(label(QString("CS %1   ·   RST %2   ·   IRQ %3").arg(pin(v.cs),pin(v.reset),pin(v.irq))));
        auto close=new QDialogButtonBox;
        close->addButton("Закрыть",QDialogButtonBox::RejectRole);
        connect(close,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
        layout->addWidget(close);
        dialog.setMinimumWidth(440);
        dialog.exec();
    });
    layout->addLayout(top);
    connect(read,&QPushButton::clicked,this,[this]{execute(Op::Read);});
    passport=label({},"passport");
    layout->addWidget(passport);
    panel=new QWidget;
    auto body=new QVBoxLayout(panel);
    body->setContentsMargins(0,0,0,0);
    summary=label({},"summary");
    body->addWidget(summary);
    auto grid=new QGridLayout;
    grid->setHorizontalSpacing(16);
    grid->setVerticalSpacing(9);
    auto combo=[&](QString id,QList<int> options,bool gpio=false) {
        auto box=new QComboBox;
        box->setObjectName(id);
        for (auto v:options) box->addItem(gpio ? pin(v) : v==255 ? "Авто" : QString::number(v),v);
        connect(box,&QComboBox::currentIndexChanged,this,[this]{updateActions();});
        return box;
    };
    name=new QLineEdit;
    name->setObjectName("name");
    name->setValidator(new QRegularExpressionValidator(QRegularExpression("[ -~]{1,15}"),name));
    name->setPlaceholderText("1–15 символов ASCII");
    connect(name,&QLineEdit::textChanged,this,[this]{updateActions();});
    timeout=new QSpinBox;
    timeout->setObjectName("timeout");
    timeout->setRange(25,100);
    connect(timeout,&QSpinBox::valueChanged,this,[this]{updateActions();});
    gain=combo("gain",{255,0,1,2,3,4,5,6,7});
    spi=combo("spi",{1,2,4});
    cpu=combo("cpu",{80,160});
    cs=combo("cs",{4,5,16},true);
    rst=combo("rst",{4,5,16,255},true);
    irq=combo("irq",{4,5,255},true);
    auto field=[&](int row,int col,QString title,QWidget *input) {
        grid->addWidget(new QLabel(title),row,col);
        grid->addWidget(input,row,col+1);
        grid->setColumnStretch(col+1,1);
    };
    field(0,0,"Имя устройства",name); field(0,2,"CPU, МГц",cpu);
    field(1,0,"RxGain, код",gain); field(1,2,"CS",cs);
    field(2,0,"Тайм-аут, мс",timeout); field(2,2,"RST",rst);
    field(3,0,"SPI, МГц",spi); field(3,2,"IRQ",irq);
    body->addLayout(grid);
    pollPanel=new QWidget;
    auto polling=new QHBoxLayout(pollPanel);
    polling->setContentsMargins(0,0,0,0);
    auto spin=[&](QString text,QString id,int min,int max) {
        auto box=new QSpinBox;
        box->setObjectName(id);
        box->setRange(min,max);
        polling->addWidget(new QLabel(text));
        polling->addWidget(box);
        connect(box,&QSpinBox::valueChanged,this,[this]{updateActions();});
        return box;
    };
    interval=spin("Опрос, мс","pollMs",100,2000);
    interval->setSingleStep(10);
    insertCount=spin("Появление, раз","insertCount",1,10);
    removeCount=spin("Удаление, раз","removeCount",1,10);
    body->addWidget(pollPanel);
    signalsPanel=new QWidget;
    auto row=new QHBoxLayout(signalsPanel);
    row->setContentsMargins(0,0,0,0);
    row->addWidget(new QLabel("LED D4"));
    const QStringList titles={"Готов","Метка","Запись","Ошибка","Lab","Сбой RC522"};
    const QStringList hints={"80 мс каждые 3 с","Одна вспышка","Две вспышки","Три вспышки",
                             "Медленное мигание","Быстрое мигание"};
    for (int i=0;i<6;++i) {
        led[i]=new QCheckBox(titles[i]);
        led[i]->setObjectName(QString("led%1").arg(i));
        led[i]->setToolTip(hints[i]);
        row->addWidget(led[i]);
        connect(led[i],&QCheckBox::toggled,this,[this]{updateActions();});
    }
    body->addWidget(signalsPanel);
    active=label({},"note");
    body->addWidget(active);
    state=label({},"state");
    body->addWidget(state);
    body->addStretch();
    auto files=new QHBoxLayout;
    auto buttons=new QHBoxLayout;
    auto button=[](QHBoxLayout *row,QString title,QString id) {
        auto b=new QPushButton(title);
        b->setObjectName(id);
        row->addWidget(b);
        return b;
    };
    auto importButton=button(files,"Импорт…","import");
    exportButton=button(files,"Экспорт…","export");
    files->addStretch();
    defaults=button(files,"Заводские настройки в RAM","defaults");
    reboot=button(files,"Перезапустить","reboot");
    reload=button(buttons,"Загрузить из Flash","reload");
    buttons->addStretch();
    apply=button(buttons,"Применить в RAM","apply");
    save=button(buttons,"Сохранить во Flash","primary");
    body->addLayout(files);
    body->addLayout(buttons);
    layout->addWidget(panel,1);
    message=label({},"message");
    layout->addWidget(message);
    connect(importButton,&QPushButton::clicked,this,[this]{
        importFile(QFileDialog::getOpenFileName(this,"Импорт черновика",{},"JSON (*.json)"));
    });
    connect(exportButton,&QPushButton::clicked,this,[this]{
        exportFile(QFileDialog::getSaveFileName(this,"Экспорт черновика","esp-rc.json","JSON (*.json)"));
    });
    for (auto [b,op]:{std::pair{apply,Op::Apply},{save,Op::Save},{reload,Op::Reload},
                      {defaults,Op::Defaults},{reboot,Op::Reboot}})
        connect(b,&QPushButton::clicked,this,[this,op]{execute(op);});
    invalidate();
}
Editor::~Editor() {
    if (worker) {worker->wait(); delete worker;}
}
void Editor::setSimulation(bool on) {
    simulated=on;
    invalidate();
}
void Editor::invalidate() {
    current={};
    details->setEnabled(false);
    panel->setEnabled(false);
    passport->setText(simulated ? "Симулятор  ·  Нажмите «Прочитать устройство»" :
        "Выберите порт D1 mini с прошивкой 0.7.0 или новее и нажмите «Прочитать устройство»");
    summary->clear();
    active->clear();
    state->clear();
    message->clear();
    fill({"",255,40,1,80,4,16,5});
}
void Editor::result(QString text,bool failed) {
    message->setStyleSheet(failed ? "color:#ad2828;" : "color:#087554;");
    message->setText(text);
}
Values Editor::values() const {
    Values v{};
    auto text=name->text().toLatin1();
    if (text.size()<=15) std::memcpy(v.name,text.constData(),text.size());
    v.timeout_ms=timeout->value();
    if (current.values.poll.interval_10ms)
        v.poll={uint8_t(interval->value()%10 ? 1 : interval->value()/10),
                uint8_t(insertCount->value()),uint8_t(removeCount->value())};
    v.gain=gain->currentData().toInt();
    v.spi_mhz=spi->currentData().toInt();
    v.cpu_mhz=cpu->currentData().toInt();
    v.cs=cs->currentData().toInt();
    v.reset=rst->currentData().toInt();
    v.irq=irq->currentData().toInt();
    if (current.values.led!=255) {
        v.led=0;
        for (int i=0;i<6;++i) if (led[i]->isChecked()) v.led|=1u<<i;
    }
    return v;
}
void Editor::fill(const Values &v) {
    filling=true;
    name->setText(QString::fromLatin1(v.name));
    timeout->setValue(v.timeout_ms);
    pollPanel->setVisible(current.values.poll.interval_10ms!=0);
    auto p=v.poll.interval_10ms ? v.poll : current.values.poll;
    interval->setValue(p.interval_10ms*10);
    insertCount->setValue(p.insert_count);
    removeCount->setValue(p.remove_count);
    for (auto [box,n]:{std::pair{gain,v.gain},{spi,v.spi_mhz},{cpu,v.cpu_mhz},
                       {cs,v.cs},{rst,v.reset},{irq,v.irq}})
        box->setCurrentIndex(box->findData(n));
    signalsPanel->setVisible(current.values.led!=255);
    if (v.led!=255)
        for (int i=0;i<6;++i) led[i]->setChecked(v.led&(1u<<i));
    filling=false;
    updateActions();
}
void Editor::updateActions() {
    if (filling || current.port.isEmpty()) return;
    message->clear();
    auto v=values();
    auto error=validate(v);
    bool changed=!equal(v,current.values);
    auto flags=current.state.flags;
    bool dirty=flags&RFID_DIRTY;
    bool locked=flags&RFID_NPART_READ_ONLY;
    apply->setEnabled(changed && error.isEmpty());
    save->setEnabled(!changed && !locked && (dirty || !current.state.slot));
    reboot->setEnabled(!dirty && !changed);
    exportButton->setEnabled(error.isEmpty());
    QStringList notes;
    if (!error.isEmpty()) notes<<error;
    else if (changed) notes<<"Черновик не применён";
    if (dirty) notes<<"Изменения RAM не сохранены";
    if (locked) notes<<"NPART только для чтения";
    if (flags&RFID_REBOOT_REQUIRED) notes<<"Требуется перезапуск";
    if (notes.isEmpty()) notes<<"Настройки соответствуют загруженному профилю";
    state->setText(notes.join("  ·  "));
    state->setStyleSheet(!error.isEmpty() ? "color:#ad2828;" : "color:#195599;");
}
void Editor::render() {
    const auto &s=current.state;
    const auto &p=current.factory;
    const auto &id=p.identity;
    QString identity=(s.valid_mask&1) ?
        QString("%1   ·   %2   ·   Ревизия %3   ·   Партия %4   ·   %5")
            .arg(id.model,id.serial,id.revision,id.batch,id.date) : "Заводской паспорт отсутствует или повреждён";
    passport->setText(identity+"\n"+QString("%1   ·   Chip ID %2   ·   FW %3   ·   Профиль %4")
        .arg(current.port).arg(current.chip,6,16,QChar('0')).arg(current.firmware,p.profile));
    const auto slot=[](int n){return n==1 ? "A" : "B";};
    summary->setText(QString("Схема %1    /    Источник %2    /    Поколение %3    /    A %4    B %5")
        .arg(s.schema).arg(s.slot ? slot(s.slot) : (s.valid_mask&1) ? "Factory" : "BSP")
        .arg(s.generation).arg(s.valid_mask&2 ? "✓" : "—",s.valid_mask&4 ? "✓" : "—"));
    auto hw=current.pins;
    active->setText(QString("Сейчас CS %1, RST %2, IRQ %3. Частоты и GPIO меняются после сохранения и перезапуска. "
        "RxGain применяется при следующем Reset или Scan.").arg(pin(hw.cs),pin(hw.reset),pin(hw.irq)));
    details->setEnabled(true);
    panel->setEnabled(true);
    fill(current.values);
}
void Editor::importFile(QString path) {
    if (path.isEmpty()) return;
    try {
        auto draft=config::load(path);
        if (draft.poll.interval_10ms && !current.values.poll.interval_10ms)
            throw std::runtime_error("Для автоопроса требуется прошивка 0.11.0");
        if (draft.led!=255 && current.values.led==255)
            throw std::runtime_error("Для профиля LED требуется прошивка 0.8.1 или новее");
        fill(draft);
        result("Файл загружен в форму. Устройство не изменено."); }
    catch (const std::exception &e) { result(QString::fromUtf8(e.what()),true); }
}
void Editor::exportFile(QString path) {
    if (path.isEmpty()) return;
    try { config::store(path,values()); result("Параметры экспортированы без паспорта"); }
    catch (const std::exception &e) { result(QString::fromUtf8(e.what()),true); }
}
void Editor::execute(Op op) {
    if (busy()) return;
    auto old=current;
    auto draft=values();
    bool sim=simulated;
    if (!sim && (op==Op::Save || op==Op::Defaults || op==Op::Reboot ||
        (op==Op::Reload && (old.state.flags&RFID_DIRTY)) ||
        ((op==Op::Reload || op==Op::Read) && !old.port.isEmpty() && !equal(draft,old.values)))) {
        QString prompt=op==Op::Save ? "Записать применённые параметры во Flash?" :
            op==Op::Defaults ? "Заменить параметры RAM заводскими?" :
            op==Op::Reboot ? "Перезапустить ESP8266?" : op==Op::Reload ? "Заменить RAM и форму сохранёнными параметрами?" : "Отбросить изменения формы?";
        if (QMessageBox::question(this,"NPART",old.port+" · "+prompt,
                QMessageBox::Yes|QMessageBox::No,QMessageBox::No)!=QMessageBox::Yes) return;
    }
    struct Outcome {Snapshot snapshot; QString error;};
    auto out=std::make_shared<Outcome>();
    worker=QThread::create([this,out,sim,op,old,draft,port=selectedPort]{
        try { out->snapshot=service.run(sim,op,old,draft,port); }
        catch (const std::exception &e) { out->error=QString::fromUtf8(e.what()); }
    });
    setEnabled(false);
    if (activity) activity(true,"Обмен с устройством");
    connect(worker,&QThread::finished,this,[this,out,op]{
        worker->wait();
        worker->deleteLater();
        worker=nullptr;
        setEnabled(true);
        if (!out->error.isEmpty()) {
            invalidate();
            result(out->error,true);
        } else {
            current=out->snapshot;
            render();
            const QStringList messages={"Параметры прочитаны","Применено в RAM","Запись Flash подтверждена",
                "Сохранённые параметры загружены","Заводские параметры применены в RAM","Перезапуск подтверждён"};
            result(messages.at(int(op)));
        }
        if (activity) activity(false,message->text());
    });
    worker->start();
}
