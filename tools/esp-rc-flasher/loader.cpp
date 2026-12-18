#include "loader.h"
#include "package.h"
#include "rfid.hpp"
#include "inspection.h"
#include <QCryptographicHash>
#include <QDir>
#include <QElapsedTimer>
#include <QLockFile>
#include <QSerialPort>
#include <QTemporaryFile>
#include <QThread>
#include <QtEndian>
#include <stdexcept>
#include <algorithm>

namespace esp {
#include "stub.inc"
static void check(bool ok,QString error) {
    if (!ok) throw std::runtime_error(error.toStdString());
}
static QByteArray word(quint32 n) {
    char bytes[4];
    qToLittleEndian(n,bytes);
    return QByteArray(bytes,4);
}
static unsigned value(const QByteArray &s,int at=0) {
    check(s.size()>=at+4,"Short packet");
    return qFromLittleEndian<quint32>(s.constData()+at);
}
QByteArray slip(const QByteArray &raw) {
    QByteArray s(1,char(0xc0));
    for (unsigned char c:raw) {
        if (c==0xc0) s.append("\xdb\xdc");
        else if (c==0xdb) s.append("\xdb\xdd");
        else s.append(char(c));
    }
    return s+char(0xc0);
}
QByteArray unpack(const QByteArray &encoded) {
    QByteArray s;
    bool escape=false;
    for (unsigned char c:encoded) {
        if (escape) {
            check(c==0xdc || c==0xdd,"Bad SLIP escape");
            s.append(char(c==0xdc ? 0xc0 : 0xdb));
            escape=false;
        } else if (c==0xdb) escape=true;
        else s.append(char(c));
    }
    check(!escape,"Short SLIP escape");
    return s;
}
QByteArray sector(const QByteArray &packet,unsigned offset) {
    check(packet.size()==4104 && value(packet)==offset,"Invalid sector offset or length");
    auto data=packet.mid(4,4096);
    check(crc32(data)==value(packet,4100),QString("CRC mismatch at %1").arg(offset));
    return data;
}

class Rom {
    QSerialPort serial;
    bool resetNeeded=false;
    void send(const QByteArray &bytes) {
        check(serial.write(bytes)==bytes.size(),"UART send failed");
        while (serial.bytesToWrite()) check(serial.waitForBytesWritten(1000),"UART TX timeout");
    }
    QByteArray read(int count,int timeout=1500) {
        QByteArray data;
        QElapsedTimer clock;
        clock.start();
        while (data.size()<count) {
            int left=timeout-int(clock.elapsed());
            check(left>0 && (serial.bytesAvailable() || serial.waitForReadyRead(left)),
                  QString("UART timeout (%1/%2)").arg(data.size()).arg(count));
            data+=serial.read(count-data.size());
        }
        return data;
    }
    unsigned response(unsigned op) {
        QByteArray encoded;
        bool started=false;
        QElapsedTimer clock;
        clock.start();
        for (;;) {
            unsigned char c=read(1,1000-int(clock.elapsed()))[0];
            if (c==0xc0) {
                if (!encoded.isEmpty()) break;
                started=true;
            } else if (started) {
                check(encoded.size()<128,"Long ROM frame");
                encoded+=char(c);
            }
        }
        auto p=unpack(encoded);
        check(p.size()==10 && p[0]==1 && unsigned(p[1])==op && p[2]==2 && !p[3]
            && !p[8] && !p[9],QString("Invalid ROM response %1").arg(QString(p.toHex())));
        return value(p,4);
    }
    unsigned command(unsigned op,const QByteArray &payload,unsigned checksum=0) {
        // Only SYNC, READ_REG and the three RAM download commands.
        check(op>=5 && op<=10 && op!=9,"Unsupported command");
        send(slip(word((payload.size()<<16)|(op<<8))+word(checksum)+payload));
        return response(op);
    }
    unsigned reg(unsigned address) { return command(10,word(address)); }
public:
    QString identity;
    ~Rom() { if (resetNeeded) reset(); }
    bool reset() {
        bool ok=serial.setDataTerminalReady(false);
        ok=serial.setRequestToSend(true) && ok;
        QThread::msleep(110);
        ok=serial.setRequestToSend(false) && ok;
        serial.close();
        resetNeeded=false;
        return ok;
    }
    unsigned identify(QString port,QString &description) {
        serial.setPortName(port);
        check(serial.setBaudRate(115200),"115200 baud unavailable");
        if (!serial.open(QIODevice::ReadWrite)) check(false,port+" "+serial.errorString());
        resetNeeded=true;
        check(serial.setDataTerminalReady(false) && serial.setRequestToSend(true),"Reset failed");
        QThread::msleep(110);
        check(serial.setDataTerminalReady(true) && serial.setRequestToSend(false),"Download mode failed");
        QThread::msleep(70);
        check(serial.setDataTerminalReady(false) && serial.clear(),"UART initialization failed");
        for (int attempt=0;;attempt++) {
            try {
                command(8,QByteArray::fromHex("07071220")+QByteArray(32,0x55));
                for (int i=1;i<8;i++) response(8);
                break;
            } catch (const std::exception &) {
                if (attempt==2) throw;
                serial.clear();
            }
        }
        check(reg(0x40001000)==0xfff0c101,"Not ESP8266 ROM");
        unsigned a=reg(0x3ff00050),b=reg(0x3ff00054),c=reg(0x3ff00058),oui=reg(0x3ff0005c)&0xffffff;
        if (!oui) {
            check(((b>>16)&255)<=1,"Unknown MAC prefix");
            oui=(b&0x10000) ? 0xacd074 : 0x18fe34;
        }
        unsigned chip=(a>>24)|(b<<8);
        auto mac=word(oui).left(3);
        std::reverse(mac.begin(),mac.end());
        mac+=char(b>>8); mac+=char(b); mac+=char(a>>24);
        identity=QString(mac.toHex(':'));
        description=QString("%1 · %2 · Chip ID %3 · MAC %4")
            .arg(port,(a&16 || c&65536) ? "ESP8285" : "ESP8266EX")
            .arg(chip,6,16,QChar('0')).arg(QString(mac.toHex(':')));
        auto code=QByteArray::fromHex(stubHex);
        check(code.size()<=1024 && stubEntry>=0x40100000 && stubEntry-0x40100000<unsigned(code.size()),"Bad stub");
        command(5,word(code.size())+word(1)+word(1024)+word(0x40100000));
        unsigned sum=0xef;
        for (unsigned char byte:code) sum^=byte;
        command(7,word(code.size())+QByteArray(12,0)+code,sum);
        command(6,word(0)+word(stubEntry));
        QThread::msleep(60);
        send("I");
        auto header=read(8);
        check(value(header)==0x32435245,"RAM reader handshake failed");
        auto id=value(header,4);
        description+=QString(" · Flash ID %1").arg(id,6,16,QChar('0'));
        unsigned power=id>>16;
        check(power>=19 && power<=24 && (id&255) && (id&255)!=255,description+" unsupported");
        return 1u<<power;
    }
    QByteArray backup(unsigned size,QString path,const Progress &progress) {
        check(!QFile::exists(path),"Destination exists");
        QTemporaryFile output(path+".XXXXXX");
        QByteArray image;
        image.reserve(size);
        check(path.isEmpty() || output.open(),"Cannot create temporary file");
        send("R");
        QThread::msleep(50);
        check(serial.setBaudRate(460800),"460800 baud unavailable");
        QCryptographicHash hash(QCryptographicHash::Sha256);
        int last=-1;
        for (unsigned at=0;at<size;at+=4096) {
            send("N");
            auto data=sector(read(4104),at);
            check(path.isEmpty() || output.write(data)==4096,"Backup write failed");
            image+=data;
            hash.addData(data);
            int pct=(at+4096)*100/size;
            if (pct!=last) progress(last=pct,QString("Flash %1%").arg(pct));
        }
        if (path.isEmpty()) return image;
        check(output.flush() && output.size()==size && output.seek(0),"Incomplete file");
        QCryptographicHash verify(QCryptographicHash::Sha256);
        check(verify.addData(&output) && verify.result()==hash.result(),"File verification failed");
        output.close();
        check(output.rename(path),"Cannot publish backup");
        output.setAutoRemove(false);
        saveIdentity(path,identity,hash.result().toHex());
        progress(100,path+" · SHA-256 "+QString(hash.result().toHex()));
        return image;
    }
    void program(const QByteArray &before,const QByteArray &target,const Progress &progress) {
        QList<int> changes;
        for (int at=capacity-4096;at>=0;at-=4096)
            if (QByteArrayView(before).sliced(at,4096)!=QByteArrayView(target).sliced(at,4096))
                changes<<at;
        progress(0,QString("Write and verify %1 sectors").arg(changes.size()));
        // From the first erase to the final readback do not cancel midway.
        int done=0;
        for (auto at:changes) {
            auto data=target.mid(at,4096);
            auto packet=word(at)+data;
            send(word(0x33524357)+packet+word(crc32(packet)));
            check(sector(read(4104,5000),at)==data,QString("Readback mismatch at %1").arg(at));
            ++done;
            progress(done*100/changes.size(),QString("Write %1/%2").arg(done).arg(changes.size()));
        }
        progress(100,"Verified all changed sectors");
    }
};

QString readDevice(QString port,QString path,Progress progress) {
    return flash(port,path,progress,Action::Read,{},{});
}

QString flash(QString port,QString path,Progress progress,Action action,QString source,QString expectedMac,
              std::function<void()> beforeWrite) {
    const bool restoring=action==Action::Restore || action==Action::Compare;
    const bool write=action==Action::Update || action==Action::Restore || action==Action::Install;
    Image image;
    if (action!=Action::Read) image=loadImage(source,restoring);
    if (write) check(!path.isEmpty() && !expectedMac.isEmpty(),"Backup destination and MAC required");
    QString root=InspectionRunner::dataPath();
    check(QDir().mkpath(root),"Station directory unavailable");
    QLockFile lock(root+"/station.lock");
    check(lock.tryLock(),"Station busy");
    if (port.isEmpty()) {
        auto ports=InspectionRunner::ports();
        check(ports.size()==1,"Connect one CH340 or specify port");
        port=ports.first();
    }
    check(path.isEmpty() || (!QFile::exists(path) && !QFile::exists(path+".json")),"Destination already exists");
    Rom rom;
    QString info;
    unsigned size=rom.identify(port,info);
    info+=QString(" · %1 KiB").arg(size/1024);
    progress(0,info);
    if (write) check(rom.identity==expectedMac.toLower(),"Wrong device MAC");
    if (restoring) check(rom.identity==image.mac,"Backup belongs to a different device");
    if (action!=Action::Read) check(size==capacity,"Expected 4 MiB");
    if (!path.isEmpty() || action!=Action::Read) {
        auto before=rom.backup(size,path,progress);
        if (action!=Action::Read) {
            auto target=image.target(before,action==Action::Install);
            if (write) {
                if (beforeWrite) beforeWrite();
                rom.program(before,target,progress);
            } else {
                check(before==target,"Verification mismatch");
                progress(100,"Verified");
            }
        }
    }
    check(rom.reset(),"Automatic reset failed");
    if (write && !restoring) {
        QThread::msleep(1800);
        rfid::Reader device(port.toUtf8().constData());
        device.ping();
        auto v=device.info();
        auto pins=device.hardware();
        bool wiring=pins.irq==(image.profile=="default" ? 5 : 255);
        if (v.major==0 && v.minor>=7) {
            // NPART overrides the compiled wiring only after a reboot.
            auto cfg=device.config();
            auto state=device.configStatus();
            if (state.slot || (state.valid_mask&1))
                wiring=pins.irq==cfg.irq && pins.cs==cfg.cs && pins.reset==cfg.reset;
        }
        check(device.board().id==1 && wiring
            && QString("%1.%2.%3").arg(v.major).arg(v.minor).arg(v.patch)==image.version,
            "Firmware identity mismatch after restart");
        progress(100,"SDK OK "+image.version+" "+image.profile);
    }
    return info;
}
}
