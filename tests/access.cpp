#include "rfid.hpp"
#include <cstdio>
#include <cstring>
#define CHECK(x) do { if (!(x)) {std::fprintf(stderr,"Failure line %d\n",__LINE__);return 1;} } while(0)
#define FAILS(x,err) do { try { x; return __LINE__; } catch (const rfid::Error &e) { CHECK(e.code==err); } } while(0)

int main() {
    using R=rfid::Reader;
    for (unsigned bits=0;bits<4096;bits++) {
        unsigned a=bits&15,b=(bits>>4)&15,c=bits>>8;
        R::AccessBytes raw{uint8_t(~(a|b<<4)),uint8_t(a<<4|(15^c)),uint8_t(b|c<<4),0x69};
        auto v=R::classicDecode(4,raw);
        for (int i=0;i<4;i++) CHECK(v.codes[i]==(((a>>i)&1)*4+((b>>i)&1)*2+((c>>i)&1)));
        constexpr unsigned dataMasks[]={0x3333,0x3003,0x3000,0x2200,0x3200,0x2000,0x3223,0};
        constexpr unsigned trailerMasks[]={0x11011,0x11111,0x01010,0x23202,0x23002,0x03200,0x03000,0x03000};
        unsigned data=v.read*4096+v.write*256+v.increment*16+v.decrement;
        unsigned trailer=v.write_key_a*65536+v.read_access*4096+v.write_access*256+v.read_key_b*16+v.write_key_b;
        CHECK(data==(dataMasks[v.codes[0]] & (v.codes[3]<=2 ? 0x1111 : 0x3333)));
        CHECK(trailer==trailerMasks[v.codes[3]]);
        for (int i=0;i<24;i++) {
            auto bad=raw;
            bad[i/8]^=1<<(i%8);
            CHECK(rfid_classic_decode_v1(4,bad.data(),&v)==RFID_BAD_ACCESS && !v.write);
        }
    }
    const R::AccessBytes factory{255,7,128,105};
    CHECK(!R::classicDecode(0,factory).write);
    for (int i=128;i<=255;++i) {
        auto v=R::classicDecode(i,factory);
        CHECK(v.group==i%16/5 && v.trailer==(i|15) && v.sector==32+(i-128)/16);
        CHECK(v.read==(v.group==3 ? 0 : 1));
    }
    const R::Key old{255,255,255,255,255,255}, a{1,2,3,4,5,6}, b{6,5,4,3,2,1};
    for (bool useB : {false,true}) {
        R r(useB ? "sim://classic-b" : "sim://classic-keys");
        auto key=useB ? RFID_KEY_B : RFID_KEY_A;
        r.scan();
        FAILS(r.classicAccess(4),RFID_NEED_AUTH);
        r.scan();
        r.classicAuth(4,old,key);
        auto v=r.classicAccess(4);
        CHECK(v.read==(useB ? 3 : 1) && v.write_key_a==(useB ? 2 : 1));
        R::AccessBytes expected{};
        std::memcpy(expected.data(),v.raw,4);
        auto stale=expected;
        stale[3]^=1;
        FAILS(r.classicRekey(4,stale,a,b),RFID_DENIED);
        r.scan();
        r.classicAuth(4,old,key);
        r.classicRekey(4,expected,a,b);
        FAILS(r.classicRead(4),RFID_NEED_AUTH);
        r.scan();
        FAILS(r.classicAuth(4,old,key),RFID_AUTH_FAILED);
        r.scan();
        r.classicAuth(4,useB ? b : a,key);
        auto after=r.classicAccess(4);
        CHECK(!std::memcmp(after.raw,v.raw,4));
        r.classicRekey(4,expected,old,old);
        r.scan();
        r.classicAuth(4,old,key);
    }
    R denied("sim://classic-b");
    denied.scan();
    denied.classicAuth(4,old);
    FAILS(denied.classicRekey(4,{0x7f,7,0x88,0x69},a,b),RFID_DENIED);
    denied.scan();
    denied.classicAuth(4,old);
    CHECK(denied.classicRead(4)[0]==4);
    R broken("sim://classic-corrupt");
    broken.scan();
    broken.classicAuth(4,old);
    FAILS(broken.classicAccess(4),RFID_BAD_ACCESS);
}
