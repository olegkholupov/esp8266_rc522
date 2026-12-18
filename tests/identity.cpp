#include "rfid.hpp"
#include <cstdio>
#define CHECK(x) do { if (!(x)) {std::fprintf(stderr,"Failure line %d\n",__LINE__);return 1;} } while(0)
int main() {
    struct Case { const char *port; int model, bytes; };
    for (auto c : {Case{"sim://",RFID_CLASSIC_1K,752}, {"sim://uid10",RFID_UNKNOWN,0},
                   {"sim://ultralight",RFID_TYPE2_CANDIDATE,0}, {"sim://ul11",RFID_UL11,48},
                   {"sim://ul21",RFID_UL21,128}, {"sim://ntag213",RFID_NTAG213,144},
                   {"sim://ntag215",RFID_NTAG215,504}, {"sim://ntag216",RFID_NTAG216,888}}) {
        rfid::Reader r(c.port);
        auto v=r.identify();
        CHECK(v.model==c.model && v.user_bytes==c.bytes);
        if (v.last_page) {
            CHECK(v.vendor_id==4 && v.probe==RFID_VERSION_OK && (v.capabilities&RFID_CAP_FAST_READ));
            CHECK(r.type2Read(0)[0]==1);
        } else if (v.model==RFID_CLASSIC_1K) {
            CHECK(!v.vendor_id && v.units==64 && v.capabilities==15);
            r.classicAuth(4,{255,255,255,255,255,255});
            CHECK(r.classicRead(4)[0]==4);
        } else CHECK(!v.capabilities && !v.vendor_id);
    }
    for (auto c : {Case{"sim://empty",RFID_NO_CARD,0},{"sim://collision",RFID_COLLISION,0},
                   {"sim://ntag213-crc",RFID_BAD_FRAME,0}}) {
        rfid::Reader r(c.port);
        try { r.identify(); return 2; }
        catch (const rfid::Error &e) { CHECK(e.code==c.model); }
    }
}
