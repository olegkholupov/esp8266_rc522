#include "rfid.hpp"
#include <cstdio>
#define CHECK(x) do { if (!(x)) {std::fprintf(stderr,"Failure line %d\n",__LINE__);return 1;} } while(0)
#define FAILS(x,err) do { try { x; return __LINE__; } catch (const rfid::Error &e) { CHECK(e.code==err); } } while(0)
int main() {
    const std::array<uint8_t,4> old{1,2,3,4},pwd{5,6,7,8};
    const std::array<uint8_t,2> pack{10,11};
    for (auto uri : {"sim://ul11","sim://ul21","sim://ntag213","sim://ntag215","sim://ntag216"}) {
        rfid::Reader r(uri);
        auto last=r.identify().last_page;
        CHECK(r.type2Security().auth0==255);
        FAILS(r.type2Password(pwd),RFID_DENIED);
        r.identify();
        r.type2Auth(old);
        r.type2Pack(pack);
        r.identify();
        CHECK(r.type2Auth(old)==pack);
        r.type2Password(pwd);
        r.identify();
        FAILS(r.type2Auth(old),RFID_AUTH_FAILED);
        r.identify();
        CHECK(r.type2Auth(pwd)==pack);
        FAILS(r.type2Policy(0,4,8),RFID_DENIED);
        r.identify();
        r.type2Auth(pwd);
        r.type2Policy(0,255,4);
        r.type2Policy(1,0,128);
        r.identify();
        FAILS(r.type2Read(4),RFID_DENIED);
        r.identify();
        r.type2Auth(pwd);
        CHECK(r.type2Security().read_protected);
        r.type2Policy(0,4,255);
        r.type2LockPermanent(4,4);
        CHECK(r.type2Security().locked[0]==16);
        if (last>15) {
            FAILS(r.type2LockPermanent(16,16),RFID_INVALID);
            unsigned start=last>=129 ? last/16*16 : last-1;
            r.type2LockPermanent(start,last);
            auto v=r.type2Security();
            CHECK(v.locked[last/8]&(1<<(last%8)));
            FAILS(r.type2Write(last,pwd),RFID_DENIED);
            r.identify();
        }
        FAILS(r.type2Write(4,pwd),RFID_DENIED);
        r.identify();
        if (last<=35) {
            for (int i=0;i<3;i++) {
                auto before=r.type2Counter(i);
                r.type2Increment(i,123);
                CHECK(r.type2Counter(i)==before+123 && r.type2Tearing(i)==0xbd);
            }
            FAILS(r.type2Increment(0,0xffffff),RFID_DENIED);
        } else {
            FAILS(r.type2Increment(2,1),RFID_DENIED);
            r.type2Auth(pwd);
            r.type2Policy(1,128,16);
            auto count=r.type2Counter();
            r.identify();
            r.type2Read(4);
            r.type2Read(4);
            CHECK(r.type2Counter()==count+1);
        }
    }
    rfid::Reader limit("sim://ntag216");
    limit.identify();
    limit.type2Auth(old);
    FAILS(limit.type2Policy(1,0,64),RFID_DENIED);
    limit.identify();
    limit.type2Auth(old);
    limit.type2Policy(0,255,4);
    limit.type2Policy(1,0,0x19);
    auto state=limit.type2Security();
    CHECK(state.counter_enabled && state.counter_protected && state.auth_limit==1);
    limit.identify();
    FAILS(limit.type2Counter(),RFID_DENIED);
    limit.identify();
    FAILS(limit.type2Auth(pwd),RFID_AUTH_FAILED);
    limit.identify();
    FAILS(limit.type2Auth(old),RFID_AUTH_FAILED);
    rfid::Reader legacy("sim://ultralight");
    legacy.scan();
    legacy.type2Info(true);
    CHECK(legacy.type2Security().legacy);
    FAILS(legacy.type2Password(pwd),RFID_DENIED);
}
