#include "lab_session.h"
#include "inspection.h"
#include <QDir>

QString LabSession::hex(unsigned value,int width) {
    return QString("%1").arg(value,width,16,QChar('0')).toUpper();
}
QString LabSession::open(bool simulate,QString selected) {
    QString port="sim://";
    if (!simulate) {
        auto root=InspectionRunner::dataPath();
        if (!QDir().mkpath(root)) throw std::runtime_error("Каталог станции недоступен");
        lock=std::make_unique<QLockFile>(root+"/station.lock");
        if (!lock->tryLock()) throw std::runtime_error("Станция занята");
        if (!InspectionRunner::validPort(selected)) throw std::runtime_error("Выберите порт ридера");
        port=selected;
    }
    reader=std::make_unique<rfid::Reader>(port.toUtf8().constData());
    auto v=reader->info();
    if (v.protocol!=1 || bool(v.simulated)!=simulate || v.major!=0 || v.minor<8)
        throw std::runtime_error("Требуется прошивка 0.8.x или новее с инженерным режимом");
    extended=v.minor>=9;
    reader->labBegin();
    return port+"  ·  VersionReg 0x"+hex(reader->reg(0x37));
}
void LabSession::close() {
    auto station=std::move(lock);
    auto connection=std::move(reader);
    if (connection) connection->labEnd();
}
QString LabSession::selfTest(uint8_t *verdict) {
    auto result=reader->selfTest();
    if (verdict) *verdict=result.verdict;
    QStringList names={"UNKNOWN","PASS","FAIL","UNSTABLE"};
    QString text=QString("Self-Test   %1   ·   VersionReg 0x%2").arg(names.at(result.verdict),hex(result.version));
    if (result.verdict==RFID_TEST_UNKNOWN) text+="   ·   Нет эталона";
    for (unsigned i=0;i<64;i+=8)
        text+="\n"+hex(i)+"   "+QByteArray(reinterpret_cast<char*>(result.signature+i),8).toHex(' ').toUpper();
    return text;
}
QString LabSession::spi(unsigned samples,unsigned mhz,unsigned *errors) {
    auto s=reader->spiTest(mhz,samples);
    if (errors) *errors=s.errors;
    QString text=QString("%1 МГц   %2   ошибок %3 / %4").arg(mhz)
        .arg(s.errors ? "FAIL" : "PASS").arg(s.errors).arg(s.samples);
    if (s.total_us) text+=QString("\nмин / сред / макс   %1 / %2 / %3 мкс")
        .arg(s.min_us).arg(s.total_us/double(samples),0,'f',2).arg(s.max_us);
    return text;
}
QString LabSession::fifoTest() {
    if (reader->reg(10)) throw std::runtime_error("Сначала освободите FIFO");
    Snapshot in{},out{};
    for (unsigned i=0;i<64;i++) in[i]=uint8_t(i*37);
    reader->fifoWrite(in.data(),64);
    reader->fifoRead(out.data(),64);
    if (in!=out) throw std::runtime_error("FIFO 64 B   FAIL");
    return "FIFO 64 B   PASS";
}

QString LabSession::control(uint8_t op,uint16_t a,uint16_t b) {
    auto s=reader->control(op,a,b);
    auto pre=((s.mode&15)<<8)|s.prescaler;
    auto reload=(s.reload_h<<8)|s.reload_l;
    return QString("TX1 %1   TX2 %2   ·   IRQ GPIO %3\n"
                   "Timer %4   ·   %5 / %6   ·   P %7   ·   %8 мс\n"
                   "ComIRQ %9   DivIRQ %10   ·   IEn %11 / %12")
        .arg(s.tx&1).arg((s.tx>>1)&1)
        .arg(s.irq_active==255 ? "—" : s.irq_active ? "LOW" : "HIGH")
        .arg(s.status&8 ? "RUN" : "STOP").arg(s.status&8 ? QString::number((s.count_h<<8)|s.count_l) : QStringLiteral("—")).arg(reload)
        .arg(pre).arg(reload*(2*pre+1)/13560.0,0,'f',3)
        .arg(hex(s.com_irq),hex(s.div_irq),hex(s.com_enable&127),hex(s.div_enable&20));
}
QString LabSession::trace() {
    auto t=reader->traceStop();
    QStringList lines={QString("SPI   %1 / 60   ·   пропущено %2").arg(t.count).arg(t.dropped)};
    for (unsigned i=0;i<t.count;++i) {
        auto &e=t.entries[i];
        auto reg=e.address&63;
        lines<<QString("%1 мкс  %2  %3  %4%5").arg(e.us,8)
            .arg(e.address&128 ? "R" : "W",hex(reg),
                 reg==9 || reg==33 || reg==34 ? "**" : hex(e.value),e.address&64 ? " ERR" : "");
    }
    return lines.join("\n");
}
