#include "rfid.hpp"
#include <cstdio>
#include <cstring>
#define CHECK(x) do { if (!(x)) {std::fprintf(stderr,"Failure line %d\n",__LINE__);return 1;} } while(0)
int main() try {
    for (int bit=0;bit<32;++bit) {
        char uri[32];
        std::snprintf(uri,sizeof uri,"sim://bit-%02d",bit);
        rfid::Reader pair(uri);
        auto field=pair.inventory();
        CHECK(field.count==2 && !field.truncated && field.collisions==1 && !field.atqa_collisions);
        for (int i=0;i<2;i++) {
            uint8_t expected[]={1,2,3,4};
            if (i) expected[bit/8]^=1u<<(bit%8);
            auto chosen=pair.selectUid(expected,4);
            CHECK(chosen.length==4 && !std::memcmp(chosen.uid,expected,4));
        }
    }
    for (auto uri : {"sim://multi-pair","sim://dominant","sim://dominant-retry"}) {
        const bool dominant=std::strstr(uri,"dominant")!=nullptr;
        const bool retry=std::strstr(uri,"retry")!=nullptr;
        rfid::Reader mixed(uri);
        auto both=mixed.inventory();
        CHECK(both.count==2 && (dominant ? !both.collisions : both.atqa_collisions && both.collisions));
        CHECK(mixed.inventoryTrace().flags==retry);
        for (int i=0;i<2;++i) {
            auto card=mixed.selectUid(both.cards[i].uid,both.cards[i].length);
            auto trace=mixed.inventoryTrace();
            CHECK(trace.count && trace.skipped==(dominant && card.length==4));
            CHECK(trace.flags==retry+2*trace.skipped);
            if (card.length==4) {
                mixed.classicAuth(4,{255,255,255,255,255,255});
                CHECK(mixed.classicRead(4)[0]==4);
            } else {
                CHECK(mixed.type2Info().last_page==225);
                CHECK(mixed.type2Read(3)[0]==0xe1);
            }
        }
        CHECK(mixed.inventory().count==2);
        try { mixed.classicRead(4); return 5; }
        catch (const rfid::Error &e) {CHECK(e.code==RFID_NEED_AUTH);}
    }
    rfid::Reader r("sim://multi");
    auto list=r.inventory();
    CHECK(list.count==6 && !list.truncated && list.collisions>=5 && list.atqa_collisions);
    int lengths[11]={};
    for (int i=0;i<list.count;i++) {
        const auto &c=list.cards[i];
        ++lengths[c.length];
        auto selected=r.selectUid(c.uid,c.length);
        CHECK(!std::memcmp(&selected,&c,sizeof c));
    }
    CHECK(lengths[4]==2 && lengths[7]==2 && lengths[10]==2);
    CHECK(r.inventory().count==6);
    r.applyPolling({10,2,2});
    r.watchMulti();
    CHECK(r.waitEvent().kind==RFID_READER_CONNECTED);
    for (int i=0;i<6;i++) CHECK(r.waitEvent().kind==RFID_CARD_INSERTED);
    CHECK(!r.waitEvent(100).kind);
    r.simulateTag(0);
    for (int i=0;i<6;i++) CHECK(r.waitEvent().kind==RFID_CARD_REMOVED);
    r.watchEnd();
    rfid::Reader crowded("sim://multi-full");
    crowded.watchMulti();
    CHECK(crowded.waitEvent().kind==RFID_READER_CONNECTED);
    CHECK(crowded.waitEvent().error==RFID_FIELD_OVERFLOW);
    uint8_t absent[]={1,2,3,7};
    try { rfid::Reader("sim://multi").selectUid(absent,4); return 2; }
    catch (const rfid::Error &e) {CHECK(e.code==RFID_WRONG_CARD);}
    CHECK(rfid::Reader("sim://empty").inventory().count==0);
    auto full=rfid::Reader("sim://multi-full").inventory();
    CHECK(full.count==8 && full.truncated);
    try { rfid::Reader("sim://multi-invalid").inventory(); return 3; }
    catch (const rfid::Error &e) {CHECK(e.code==RFID_COLLISION);}
    for (auto port:{"sim://","sim://uid7","sim://uid10","sim://ntag216"}) {
        rfid::Reader one(port);
        auto single=one.inventory();
        CHECK(single.count==1 && !single.truncated && !single.collisions);
        auto c=one.selectUid(single.cards[0].uid,single.cards[0].length);
        if (!c.sak) CHECK(one.type2Info().last_page==225);
        if (c.length==4) {
            one.classicAuth(4,{255,255,255,255,255,255});
            CHECK(one.classicRead(4)[0]==4);
        }
    }
    for (auto port:{"sim://bcc","sim://crc","sim://silent"}) {
        try {rfid::Reader(port).inventory();return 4;}
        catch (const rfid::Error &e) {CHECK(e.code==RFID_BAD_FRAME || e.code==RFID_CARD_TIMEOUT);}
    }
} catch(const std::exception &e) {std::fprintf(stderr,"%s\n",e.what());return 5;}
