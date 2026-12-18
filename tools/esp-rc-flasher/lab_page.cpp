#include "lab_page.h"
#include <QComboBox>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QSpinBox>
#include <QStandardItemModel>
#include <QTableView>
#include <QThread>
#include <QTimer>
#include <QTabWidget>
#include <QCheckBox>
#include <QVBoxLayout>

LabPage::LabPage() {
    auto root=new QVBoxLayout(this);
    auto top=new QHBoxLayout;
    auto title=new QLabel("RC522 Lab");
    title->setObjectName("title");
    top->addWidget(title);
    top->addStretch();
    toggle=new QPushButton("Войти в инженерный режим");
    toggle->setObjectName("primary");
    top->addWidget(toggle);
    root->addLayout(top);
    status=new QLabel;
    status->setWordWrap(true);
    root->addWidget(status);
    panel=new QWidget;
    auto split=new QHBoxLayout(panel);
    split->setContentsMargins(0,0,0,0);
    split->setSpacing(18);
    root->addWidget(panel,1);
    auto left=new QVBoxLayout;
    split->addLayout(left,5);
    table=new QTableView;
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->verticalHeader()->hide();
    table->verticalHeader()->setDefaultSectionSize(26);
    model=new QStandardItemModel(table);
    model->setHorizontalHeaderLabels({"Адрес","Регистр","HEX","Биты","Маска"});
    table->setModel(model);
    table->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    table->horizontalHeader()->setSectionResizeMode(1,QHeaderView::Stretch);
    left->addWidget(table,1);
    selection=new QLabel("Выберите регистр");
    left->addWidget(selection);
    auto regs=new QHBoxLayout;
    left->addLayout(regs);
    auto refresh=new QPushButton("Снимок");
    bits=new QSpinBox;
    bits->setRange(0,255);
    bits->setDisplayIntegerBase(16);
    bits->setPrefix("0x");
    write=new QPushButton("Записать по маске");
    regs->addWidget(refresh);
    regs->addWidget(bits,1);
    regs->addWidget(write);
    connect(table->selectionModel(),&QItemSelectionModel::currentChanged,this,[this]{selected();});
    connect(refresh,&QPushButton::clicked,this,[this]{
        run(Task::Run,[]{return QString("Снимок обновлён");});
    });
    connect(write,&QPushButton::clicked,this,[this]{
        auto addr=table->currentIndex().row();
        auto mask=rfid_lab_mask(addr);
        auto value=bits->value()&mask;
        run(Task::Run,[this,addr,mask,value]{
            auto after=lab.device().modify(addr,mask,value);
            return "Reg 0x"+LabSession::hex(addr)+" → 0x"+LabSession::hex(after);
        });
    });
    auto right=new QVBoxLayout;
    split->addLayout(right,4);
    auto tabs=new QTabWidget;
    auto tools=new QWidget;
    auto column=right;
    column->addWidget(tabs);
    right=new QVBoxLayout(tools);
    tabs->addTab(tools,"FIFO · CRC · SPI");
    engineering=new QWidget;
    tabs->addTab(engineering,"RF · Timer · IRQ · Trace");
    auto grid=new QGridLayout(engineering);
    auto numeric=[grid](int row,int col,int max,int value,bool hex=false) {
        auto box=new QSpinBox;
        box->setRange(0,max);
        box->setValue(value);
        if (hex) {box->setDisplayIntegerBase(16); box->setPrefix("0x");}
        grid->addWidget(box,row,col);
        return box;
    };
    auto button=[this,grid](int row,int col,QString label,QString id,auto action) {
        auto b=new QPushButton(label);
        b->setObjectName(id);
        grid->addWidget(b,row,col);
        connect(b,&QPushButton::clicked,this,action);
    };
    auto control=[this](uint8_t op,int a=0,int b=0) {
        run(Task::Run,[this,op,a,b]{return lab.control(op,a,b);});
    };
    button(0,0,"RF вкл.","rfOn",[=]{control(RFID_LAB_RF,1);});
    button(0,1,"RF выкл.","rfOff",[=]{control(RFID_LAB_RF,0);});
    button(0,2,"Статус","status",[=]{control(RFID_LAB_STATUS);});
    grid->addWidget(new QLabel("Prescaler"),1,0);
    grid->addWidget(new QLabel("Reload"),1,1);
    auto repeat=new QCheckBox("Повтор");
    grid->addWidget(repeat,1,2);
    auto pre=numeric(2,0,4095,1694);
    auto reload=numeric(2,1,65535,100);
    reload->setMinimum(1);
    button(2,2,"Старт","startTimer",[=]{
        control(repeat->isChecked() ? RFID_LAB_REPEAT : RFID_LAB_START,pre->value(),reload->value());
    });
    grid->addWidget(new QLabel("Com IRQ"),3,0);
    grid->addWidget(new QLabel("Div IRQ"),3,1);
    button(3,2,"Стоп","stopTimer",[=]{control(RFID_LAB_STOP);});
    auto com=numeric(4,0,127,1,true);
    auto div=new QComboBox;
    for (int v:{0,4,16,20}) div->addItem("0x"+LabSession::hex(v),v);
    grid->addWidget(div,4,1);
    button(4,2,"Маски","enableIrq",[=]{control(RFID_LAB_ENABLE,com->value(),div->currentData().toInt());});
    button(5,2,"Сброс IRQ","clearIrq",[=]{control(RFID_LAB_CLEAR,com->value(),div->currentData().toInt());});
    button(5,0,"Трасса ▶","traceStart",[this]{
        run(Task::Run,[this]{lab.device().traceStart();return QString("Идёт запись SPI. Выполните операцию и нажмите «Показать».");});
    });
    button(5,1,"Показать","traceStop",[this]{run(Task::Run,[this]{return lab.trace();});});
    right->addWidget(new QLabel("FIFO и CRC-A   /   1–64 байта HEX"));
    auto input=new QLineEdit("30 04");
    input->setObjectName("hex");
    right->addWidget(input);
    auto fifo=new QHBoxLayout;
    auto put=new QPushButton("В FIFO");
    auto get=new QPushButton("Читать");
    auto clear=new QPushButton("Очистить");
    for (auto b:{put,get,clear}) fifo->addWidget(b);
    right->addLayout(fifo);
    auto tests=new QHBoxLayout;
    auto crc=new QPushButton("CRC-A");
    auto loop=new QPushButton("FIFO 64");
    auto self=new QPushButton("Self-Test");
    crc->setObjectName("crc");
    loop->setObjectName("loop");
    self->setObjectName("selfTest");
    for (auto b:{crc,loop,self}) tests->addWidget(b);
    right->addLayout(tests);
    auto submit=[this,input](bool checksum){
        auto hex=input->text().remove(QRegularExpression("\\s"));
        if (!QRegularExpression("^[0-9A-Fa-f]{2,128}$").match(hex).hasMatch() || hex.size()%2) {
            output->setPlainText("Введите от 1 до 64 полных байтов HEX");
            return;
        }
        auto data=QByteArray::fromHex(hex.toLatin1());
        run(Task::Run,[this,data,checksum]{
            auto p=reinterpret_cast<const uint8_t*>(data.constData());
            if (checksum) return "CRC-A   0x"+LabSession::hex(lab.device().crcA(p,data.size()),4)+"   PASS";
            lab.device().fifoWrite(p,data.size());
            return QString("В FIFO записано %1 Б").arg(data.size());
        });
    };
    connect(put,&QPushButton::clicked,this,[submit]{submit(false);});
    connect(crc,&QPushButton::clicked,this,[submit]{submit(true);});
    connect(get,&QPushButton::clicked,this,[this]{
        run(Task::Run,[this]{
            auto n=lab.device().reg(10);
            if (!n) return QString("FIFO пуст");
            QByteArray data(n,0);
            lab.device().fifoRead(reinterpret_cast<uint8_t*>(data.data()),n);
            return QString::fromLatin1(data.toHex(' ').toUpper());
        });
    });
    connect(clear,&QPushButton::clicked,this,[this]{
        run(Task::Run,[this]{lab.device().fifoFlush();return QString("FIFO очищен");});
    });
    connect(loop,&QPushButton::clicked,this,[this]{run(Task::Run,[this]{return lab.fifoTest();});});
    connect(self,&QPushButton::clicked,this,[this]{run(Task::Run,[this]{return lab.selfTest();});});
    auto spi=new QHBoxLayout;
    auto speed=new QComboBox;
    speed->addItem("Все частоты",0);
    for (int mhz:{1,2,4,8}) speed->addItem(QString("%1 МГц").arg(mhz),mhz);
    auto count=new QSpinBox;
    count->setRange(1,10000);
    count->setValue(1024);
    auto test=new QPushButton("Тест SPI");
    test->setObjectName("spi");
    spi->addWidget(speed,1);
    spi->addWidget(count);
    spi->addWidget(test);
    right->addLayout(spi);
    connect(test,&QPushButton::clicked,this,[this,speed,count]{
        int freq=speed->currentData().toInt(),n=count->value();
        run(Task::Run,[this,freq,n]{
            QStringList results;
            for (auto f:{1,2,4,8}) if (!freq || freq==f) results<<lab.spi(n,f);
            return results.join("\n");
        });
    });
    right=column;
    output=new QPlainTextEdit;
    output->setReadOnly(true);
    output->setObjectName("result");
    right->addWidget(output,1);
    auto note=new QLabel("Self-Test сбрасывает регистры. Снимок не читает данные FIFO. При выходе восстанавливается профиль устройства.");
    note->setObjectName("note");
    note->setWordWrap(true);
    right->addWidget(note);
    heartbeat=new QTimer(this);
    heartbeat->setInterval(4000);
    connect(heartbeat,&QTimer::timeout,this,[this]{if (!worker && lab.active()) run(Task::Keep);});
    connect(toggle,&QPushButton::clicked,this,[this]{run(lab.active() ? Task::End : Task::Begin);});
    setSimulation(false);
}

void LabPage::setSimulation(bool on) {
    simulate=on;
    status->setText(on ? "Симулятор  ·  Измерение времени SPI недоступно" :
        "Для RF, таймера, IRQ и трассы нужна Firmware 0.9.0. Вход завершает текущий сеанс карты и сбрасывает MFRC522.");
    panel->setEnabled(false);
    output->clear();
    model->setRowCount(0);
    haveSnapshot=false;
}
LabPage::~LabPage() {
    if (worker) {worker->wait();delete worker;}
}
void LabPage::stop() {
    closing=true;
    if (!worker && lab.active()) run(Task::End);
}
void LabPage::selected() {
    int reg=table->currentIndex().row();
    int mask=reg<0 ? 0 : rfid_lab_mask(reg);
    auto name=reg<0 ? QString{} : model->index(reg,1).data().toString()+"  ·  0x"+LabSession::hex(reg)+"  ·  ";
    selection->setText(name+(mask ? "Маска 0x"+LabSession::hex(mask) : "Только чтение"));
    write->setEnabled(mask);
    bits->setEnabled(mask);
    if (reg>=0) bits->setValue(previous[reg]);
}
void LabPage::render(const LabSession::Snapshot &data) {
    static const char *names[]={
        "","Command","ComIEn","DivIEn","ComIrq","DivIrq","Error","Status1",
        "Status2","FIFOData","FIFOLevel","WaterLevel","Control","BitFraming","Coll","",
        "","Mode","TxMode","RxMode","TxControl","TxASK","TxSel","RxSel",
        "RxThreshold","Demod","","","MfTx","MfRx","","SerialSpeed",
        "","CRCResultH","CRCResultL","","ModWidth","","RFCfg","GsN",
        "CWGsP","ModGsP","TMode","TPrescaler","TReloadH","TReloadL","TCounterH","TCounterL",
        "","TestSel1","TestSel2","TestPinEn","TestPinValue","TestBus","AutoTest","Version",
        "AnalogTest","TestDAC1","TestDAC2","TestADC","","","",""};
    model->setRowCount(64);
    for (int i=0;i<64;i++) {
        table->setRowHidden(i,!rfid_lab_readable(i));
        if (!rfid_lab_readable(i)) continue;
        int mask=rfid_lab_mask(i);
        QStringList line={LabSession::hex(i),names[i],LabSession::hex(data[i]),
            QString::number(data[i],2).rightJustified(8,'0'),mask ? LabSession::hex(mask) : "—"};
        for (int j=0;j<5;j++) {
            auto idx=model->index(i,j);
            model->setData(idx,line[j]);
            model->setData(idx,haveSnapshot && previous[i]!=data[i] ? QVariant(QColor("#ffdfa1")) : QVariant(),Qt::BackgroundRole);
        }
    }
    previous=data;
    haveSnapshot=true;
    if (!table->currentIndex().isValid()) table->setCurrentIndex(model->index(0x26,0));
    table->scrollTo(table->currentIndex(),QAbstractItemView::EnsureVisible);
    selected();
}
void LabPage::run(Task task,std::function<QString()> action) {
    if (worker) return;
    if (task!=Task::Keep) {
        toggle->setEnabled(false);
        panel->setEnabled(false);
    }
    if (task==Task::Begin) {
        haveSnapshot=false;
        output->clear();
        activity(true,"Открытие сессии");
    }
    struct Result {
        QString text;
        LabSession::Snapshot data{};
        bool error=false,updated=false;
    };
    auto result=std::make_shared<Result>();
    worker=QThread::create([this,task,action,result,port=selectedPort]{
        try {
            switch (task) {
            case Task::Begin: result->text=lab.open(simulate,port); break;
            case Task::End: lab.close(); result->text="Инженерный режим завершён"; return;
            case Task::Keep: lab.device().labKeep();return;
            case Task::Run: result->text=action();break;
            }
            result->data=lab.device().registers();
            result->updated=true;
        } catch (const std::exception &e) {
            result->error=true;
            result->text=QString::fromUtf8(e.what());
            auto code=dynamic_cast<const rfid::Error*>(&e);
            if (code && code->code==RFID_LAB_FIFO) result->text="Проверьте уровень FIFO. Буфер занят, пуст или переполнен.";
            if (code && code->code==RFID_LAB_TIMEOUT) result->text="TIMEOUT · MFRC522 не завершил команду";
            if (task!=Task::Run || (code && code->code!=RFID_LAB_FIFO &&
                code->code!=RFID_LAB_DENIED && code->code!=RFID_LAB_TIMEOUT)) {
                try { lab.close(); } catch (...) { result->text+=" · Проверьте восстановление считывателя"; }
            }
        }
    });
    connect(worker,&QThread::finished,this,[this,result,task]{
        worker->wait();
        worker->deleteLater();
        worker=nullptr;
        const bool active=lab.active();
        if (closing && active) { run(Task::End); return; }
        if (task==Task::Keep && !result->error) return;
        toggle->setEnabled(true);
        panel->setEnabled(active);
        engineering->setEnabled(active && lab.extended);
        toggle->setText(active ? "Завершить сеанс" : "Войти в инженерный режим");
        if (active) heartbeat->start(); else heartbeat->stop();
        if (result->updated) render(result->data);
        if (!active || task==Task::Begin) status->setText(result->text);
        if (task==Task::Run || result->error) output->setPlainText(result->text);
        // Never forward the FIFO contents to the application log.
        activity(active,task==Task::Run ? (result->error ? "Ошибка операции" : "Диагностика завершена")
                                        : result->text.section('\n',0,0));
    });
    worker->start();
}
