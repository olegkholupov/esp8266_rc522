#include "protocol.h"
#include "reference.h"
#include <QPdfWriter>
#include <QTextDocument>
#include <QMap>

namespace otk {
QString statusText(QString status) {
    static const QMap<QString,QString> names={
        {"WAIT","Ожидает"},{"RUN","В работе"},{"ACTION","Действие"},{"PASS","Пройден"},
        {"BLOCKED","Блокирован"},{"INCOMPLETE","Прерван"},{"FAIL","Ошибка"},
        {"REVIEW","Проверить"},{"SKIP","Пропущен"},{"RECOVERY","Восстановление"},
        {"SIMULATED","Симуляция"},{"QUICK","Диагностика"},{"PILOT","Пилот"}};
    return names.value(status,status);
}
QJsonArray planRows(QString profile,bool legacy,bool phases) {
    QJsonArray rows;
    auto add=[&](QString id,QString title,QString expected) {
        rows.append(QJsonObject{{"stepId",id},{"group",id.section('.',0,0)},{"title",title},
            {"status","WAIT"},{"expected",expected},{"description",expected},{"required",true}});
    };
    auto command=[&](QString prefix,QString key,QString family,QString name,QString op,QString expected,
                     QString layer="PICC",bool required=true) {
        add(prefix+key,family+" · "+name+(op.isEmpty()?QString{}:" "+op),expected);
        auto row=rows.last().toObject();
        row["cardProfile"]=family;
        row["layer"]=layer;
        row["commandId"]=prefix+key;
        row["phase"]=key.section('.',0,0);
        row["opcode"]=op;
        row["required"]=required;
        row["evidence"]="SDK";
        rows[rows.size()-1]=row;
    };
    auto activation=[&](QString prefix,QString family) {
        command(prefix,"SCAN",family,"ISO-A Scan","","ATQA, UID, SAK · суммарная активация","ISO 14443-A");
        if (phases) {
            auto iso=[&](QString key,QString title,QString opcode,QString expected) {
                command(prefix,key,family,title,opcode,expected,"ISO 14443-A");
            };
            for (int pass=0;pass<2;++pass) {
                if (pass) {
                    iso("HLTA","HLTA","0x50 00","Нет ответа до TimerIRq");
                    iso("QUIET","REQA после HLTA","0x26","Метка остаётся в HALT");
                }
                QString op=pass?"WUPA":"REQA";
                iso(op,op,pass?"0x52":"0x26","ATQA совпадает");
                for (int level=1;level<=(family=="Classic 1K"?1:2);++level) {
                    QString cl="CL"+QString::number(level);
                    QString key=op+"."+cl;
                    QString sel=level==1?"0x93":"0x95";
                    iso(key+".AC",op+" "+cl+" ANTICOLLISION",sel+" 20","Фрагмент UID и BCC");
                    iso(key+".SEL",op+" "+cl+" SELECT",sel+" 70","SAK и CRC-A");
                }
            }
            return;
        }
        for (auto key:{"REQA","HLTA"})
            command(prefix,key,family,key,QString(key)=="REQA"?"0x26":"0x50 00","Управляемая сессия","ISO 14443-A",false);
    };
    auto type2=[&](QString prefix,QString family,int pages) {
        if (pages!=16) command(prefix,"VERSION",family,"GET_VERSION","0x60","Модель и размер памяти");
        auto range=QString("0x00–0x%1").arg(pages-1,2,16,QChar('0'));
        command(prefix,"READ",family,"READ","0x30",range);
        if (pages!=16) command(prefix,"FAST",family,"FAST_READ","0x3A",range+" · совпадает с READ");
    };
    add("ESP.ID","1 · ESP8266","D1 mini · Firmware 0.15.0 · протокол 1");
    add("ESP.FLASH","Flash","4 МиБ · карта 4");
    add("ESP.PASSPORT","Заводской паспорт","Проверка модели, партии и ревизии");
    add("ESP.NPART","NPART","Схема 1 · активный профиль без изменений");
    add("ESP.GPIO","Распиновка","CS 4 · RST 16 · IRQ 5 · SPI 14/12/13 · LED 2");
    add("ESP.USB","USB Serial","50 Ping без ошибок");
    if (profile!="quick") add("ESP.LED","Светодиод D4","Две вспышки за 7 с и подтверждение оператора");
    add("RC.RESET","2 · MFRC522","Три сброса с одинаковым VersionReg");
    for (int mhz:{1,2,4,8}) if (mhz!=8 || profile=="extended")
        add("RC.SPI"+QString::number(mhz),QString("SPI %1 МГц").arg(mhz),
            profile=="extended" ? "10 000 чтений без ошибок" : "1024 чтения без ошибок");
    add("RC.FIFO","FIFO","64 байта с обратной проверкой");
    add("RC.CRC","CRC-A","30 04 → EE26");
    add("RC.SELF","Self-Test","Две совпадающие сигнатуры и эталон");
    if (profile!="quick") {
        add("RC.TIMER","Таймер и IRQ","Однократный и периодический режим");
        add("RC.IRQ","CRC IRQ","HIGH → LOW → HIGH");
        add("RC.RF","Управление RF","Выключение и включение TX1 и TX2");
        add("RC.EMPTY","Пустое поле","Три последовательных NO_CARD");
        for (auto prefix:{QString("CL."),QString("NT.")}) {
            bool cl=prefix=="CL.";
            if (!cl) add("GAP.EMPTY","Смена эталона","Снимите Classic 1K");
            add(prefix+"CARD",cl ? "3 · Classic 1K" : "4 · NTAG216","ISO 14443-A · выбор и сверка UID");
            QString family=cl?"Classic 1K":"NTAG216";
            if (!legacy) activation(prefix,family);
            add(prefix+"SERIES","Стабильность",profile=="extended" ? "100 выборов" : "20 выборов");
            if (profile=="extended") add(prefix+"EDGE","Граничная позиция","100 выборов на границе");
            if (!legacy && cl) {
                for (int i=0;i<16;++i) {
                    auto suffix="."+QString::number(i);
                    auto sector=QString("S%1 ").arg(i,2,16,QChar('0'));
                    command(prefix,"AUTH"+suffix,family,sector+"AUTH A","0x60","Аутентификация сектора");
                    command(prefix,"READ"+suffix,family,sector+"READ","0x30","Четыре блока по 16 байт");
                }
            } else if (!legacy) type2(prefix,family,226);
            if (!legacy) add(prefix+"IMAGE",family+" · дамп","SHA-256 и доступность тестовой области");
            else add(prefix+"READ",cl ? "Аутентификация и дамп" : "GET_VERSION и дамп",
                cl ? "16 секторов, 64 блока" : "READ = FAST_READ · 226 страниц");
            if (!cl) add("NT.NDEF","NDEF","Декодирование и проверка свободной страницы");
            if (!legacy) command(prefix,"WRITE",family,"WRITE",cl?"0xA0":"0xA2",cl?"Блок 0x04":"Страница 0x0E");
            else add(prefix+"WRITE",cl ? "Запись блока 4" : "Запись страницы 14","Тестовый шаблон A5");
            add(prefix+"CHECK","Контрольная вычитка","Изменена только тестовая область");
            add(prefix+"RESTORE","Восстановление","Сверка SHA-256 полного видимого дампа");
        }
        if (!legacy && profile=="extended") {
            for (auto family:{QString("Ultralight"),QString("NTAG213"),QString("NTAG215")}) {
                auto prefix=family+".";
                activation(prefix,family);
                type2(prefix,family,family=="Ultralight"?16:family=="NTAG213"?40:130);
                add(prefix+"IMAGE",family+" · дамп","Контроль эталона по SHA-256");
            }
        }
        if (profile=="extended") add("END.POWER","Цикл питания","Повторное подключение и идентификация");
    }
    add("END.PROFILE","5 · Завершение","Паспорт, NPART, LED и штатный режим");
    return rows;
}
QString verdict(const QJsonArray &steps,bool qualified) {
    bool incomplete=steps.isEmpty(),review=!qualified;
    for (auto item:steps) {
        auto row=item.toObject();
        auto state=row["status"].toString();
        if (state=="FAIL" && row["source"]=="device") return "FAIL";
        if (state=="REVIEW") review=true;
        else if (state!="PASS" && (row["required"].toBool(true) || state!="SKIP")) incomplete=true;
    }
    return incomplete ? "INCOMPLETE" : review ? "REVIEW" : "PASS";
}
QJsonObject loadObject(const QString &path) {
    QFile f(path);
    require(f.open(QIODevice::ReadOnly) && f.size()<=2*1024*1024,"Файл ОТК недоступен");
    auto obj=QJsonDocument::fromJson(f.readAll()).object();
    require(!obj.isEmpty(),"Повреждён файл ОТК");
    return obj;
}
void writePdf(const QString &path,const QJsonObject &r) {
    QSaveFile file(path);
    require(file.open(QIODevice::WriteOnly),"Не удалось открыть PDF");
    {
        QPdfWriter pdf(&file);
        pdf.setPageSize(QPageSize(QPageSize::A4));
        pdf.setResolution(96);
        pdf.setTitle("ESP-RC · ОТК "+r["id"].toString());
        auto val=[&](QString key){return r[key].toVariant().toString().toHtmlEscaped();};
        QString html="<style>body{font-family:Arial;font-size:10pt;color:#15304b} th{background:#193b59;color:white} td{background:#eff4f8}</style>";
        html+="<h2>ESP-RC &nbsp; / &nbsp; Протокол ОТК · "+val("serial")+"</h2>";
        html+=val("id")+" · "+val("started")+"<br>"+val("model")+" · рев. "+val("revision")+" · партия "+val("batch")+
              " · ESP "+val("chip")+" · FW "+val("firmware")+"<br>Профиль "+val("profile")+" · "+val("station")+
              " · "+val("operator")+" · Flasher "+val("app")+"<br><b>"+val("conclusion")+"</b><br>";
        html+="<table width='100%' cellpadding='3' cellspacing='1'><thead><tr><th width='19%'>Статус</th><th width='32%'>Название</th><th>Описание</th></tr></thead>";
        for (auto v:r["steps"].toArray()) {
            auto step=v.toObject();
            html+="<tr><td>"+statusText(step["status"].toString())+"</td><td>"+step["title"].toString().toHtmlEscaped()+
                  "</td><td>"+step["description"].toString().toHtmlEscaped()+"</td></tr>";
        }
        html+="</table><p><b>"+val("conclusion")+"</b> · "+val("finished")+" · "+val("durationMs")+
              " мс<br>"+val("reason")+"<br>Оператор ____________________</p>";
        QTextDocument doc;
        doc.setPageSize(QSizeF(pdf.width(),pdf.height()));
        doc.setHtml(html);
        doc.print(&pdf);
    }
    require(file.size()>1000 && file.commit(),"Не удалось сохранить PDF");
}
}
