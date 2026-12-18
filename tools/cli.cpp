#include "rfid.hpp"
#include <cstdio>
#include <cstring>

int main(int argc, char **argv) {
    if (argc != 2 && !(argc==3 && (!std::strcmp(argv[2],"scan") ||
        !std::strcmp(argv[2],"ndef") || !std::strcmp(argv[2],"type2") || !std::strcmp(argv[2],"ultralight")))) {
        std::puts("Usage: rfid-cli <COM3|/dev/ttyUSB0|sim://> [scan|type2|ultralight|ndef]");
        return 2;
    }
    try {
        rfid::Reader r(argv[1]);
        r.ping();
        auto i = r.info();
        std::printf("%s protocol=%d firmware=%d.%d.%d\n",
                    i.simulated ? "Simulator" : "Device",
                    i.protocol, i.major, i.minor, i.patch);
        auto board = r.board();
        auto pins = r.hardware();
        auto flash = r.flash();
        std::printf("%s GPIO CS=%u RST=%u IRQ=%u SCK=%u MISO=%u MOSI=%u (255=unused)\n",
                    board.name,pins.cs,pins.reset,pins.irq,pins.sck,pins.miso,pins.mosi);
        std::printf("Flash profile=%u MB map=%u\n",flash.megabytes,flash.map);
        if (argc==3) {
            std::printf("VersionReg=%02X\n",r.reset());
            auto card=r.scan();
            std::printf("ATQA=%02X%02X SAK=%02X UID=",card.atqa[0],card.atqa[1],card.sak);
            for (unsigned j=0;j<card.length;j++) std::printf("%02X",card.uid[j]);
            std::puts("");
            if (std::strcmp(argv[2],"scan")) {
                bool legacy=!std::strcmp(argv[2],"ultralight");
                auto tag=r.type2Info(legacy);
                const char *name=legacy ? "Ultralight (explicit)" : tag.last_page==15 ? "MF0UL11" :
                    tag.last_page==35 ? "MF0UL21" : tag.last_page==39 ? "NTAG213" :
                    tag.last_page==129 ? "NTAG215" : "NTAG216";
                std::printf("%s pages=4..%u user_bytes=%u\n",name,tag.last_page,4*(tag.last_page-3));
                if (!std::strcmp(argv[2],"ndef")) {
                    auto message=r.readNdef();
                    std::printf("NDEF bytes=%zu records=%zu\n",message.raw.size(),message.records.size());
                    for (const auto &rec : message.records) {
                        static constexpr const char *names[]={"Raw","Text","URI","MIME","vCard","Wi-Fi","Bluetooth","Smart Poster"};
                        const char *kind=rec.kind<8 ? names[rec.kind] : "Raw";
                        std::printf("%s TNF=%u payload=%u lang=%s ",kind,rec.tnf,rec.payload_len,rec.language);
                        for (unsigned j=0;j<rec.text_len;j++) {
                            unsigned c=rec.text[j];
                            if (c<32 || c==127) std::printf("\\x%02X",c);
                            else std::putchar(c);
                        }
                        std::puts("");
                    }
                }
            }
        }
        return i.protocol != 1;
    } catch (const std::exception &e) {
        std::fprintf(stderr,"%s\n",e.what());
        return 1;
    }
}
