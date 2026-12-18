#include "rfid.hpp"
#include <cstdio>
#define CHECK(x) do { if (!(x)) {std::fprintf(stderr,"Failed at %d: %s\n",__LINE__,#x);return 1;} } while(0)
int main() {
    struct Case { const char *port; int failed,error; };
    for (auto c : {Case{"sim://empty",1,RFID_NO_CARD}, {"sim://silent",1,RFID_CARD_TIMEOUT},
                   {"sim://bcc",2,RFID_BAD_FRAME},{"sim://crc",3,RFID_BAD_FRAME},
                   {"sim://collision",2,RFID_COLLISION},{"sim://halt-reply",8,RFID_BAD_FRAME},
                   {"sim://reqa-reply",9,RFID_BAD_FRAME},{"sim://no-wake",10,RFID_NO_CARD},
                   {"sim://swapped",12,RFID_WRONG_CARD}}) {
        rfid::Reader r(c.port);
        auto s=r.isoSession();
        CHECK(s.failed==c.failed && s.error==c.error);
        for (int i=c.failed;i<16;++i) CHECK(!s.phases[i].observed);
        r.ping();
    }
    for (auto port:{"sim://","sim://uid7","sim://uid10","sim://ntag216","sim://ultralight"}) {
        rfid::Reader r(port);
        auto card=r.scan();
        auto s=r.isoSession();
        CHECK(!s.failed && !s.error && s.version==1);
        for (int i:{0,7,8,9}) CHECK(s.phases[i].observed);
        for (int base:{1,10}) for (int cl=0;cl<3;++cl) {
            auto a=s.phases[base+cl*2], b=s.phases[base+cl*2+1];
            CHECK(a.observed==(card.length>=4+3*cl) && a.observed==b.observed);
            CHECK(!(a.data[0]^a.data[1]^a.data[2]^a.data[3]^a.data[4]));
        }
        CHECK(r.scan().length==card.length);
    }
}
