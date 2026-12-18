#include "rfid.hpp"
#include <cstdio>
#define CHECK(x) do { if (!(x)) {std::fprintf(stderr,"Failure at %d: %s\n",__LINE__,#x);return 1;} } while(0)
int main() {
    static_assert(sizeof(rfid_event_v1)==32);
    rfid::Reader r("sim://");
    auto defaults=r.polling();
    CHECK(defaults.interval_10ms==25 && defaults.insert_count==2 && defaults.remove_count==3);
    for (rfid_poll_v1 bad:{rfid_poll_v1{9,2,3},{201,2,3},{10,0,1},{10,1,11}}) {
        try { r.applyPolling(bad); return 2; }
        catch (const rfid::Error &e) {CHECK(e.code==RFID_CONFIG_INVALID);}
    }
    r.applyPolling({10,2,3});
    CHECK(r.configStatus().flags&RFID_DIRTY);
    r.saveConfig();
    r.reboot();
    CHECK(r.polling().interval_10ms==10 && r.configStatus().generation==1);
    r.simulateTag(0);
    r.watchBegin();
    CHECK(r.waitEvent().kind==RFID_READER_CONNECTED);
    CHECK(!r.waitEvent(0).kind);
    r.simulateTag(1);
    auto a=r.waitEvent();
    CHECK(a.kind==RFID_CARD_INSERTED && a.sequence==1 && a.length==4 && !a.previous_length);
    CHECK(!r.waitEvent(0).kind);
    r.simulateTag(0);
    CHECK(!r.waitEvent(0).kind);
    r.simulateTag(1);
    CHECK(!r.waitEvent(150).kind);
    r.simulateTag(2);
    auto b=r.waitEvent();
    CHECK(b.kind==RFID_CARD_CHANGED && b.previous_length==4 && b.length==7 && b.sequence==2);
    r.simulateTag(0);
    auto c=r.waitEvent();
    CHECK(c.kind==RFID_CARD_REMOVED && c.previous_length==7 && !c.length && c.sequence==3);
    r.watchEnd();
    r.simulateTag(1);
    r.watchBegin();
    CHECK(r.scan().length==4);
    try { r.waitEvent(0); return 3; }
    catch (const rfid::Error &e) { CHECK(e.code==RFID_WATCH_INACTIVE); }
    r.applyPolling({10,1,1});
    r.watchBegin();
    CHECK(r.waitEvent().kind==RFID_READER_CONNECTED);
    for (int i=0;i<12;i++) { r.simulateTag(i%2); r.ping(); r.ping(); }
    CHECK(r.waitEvent().overflow);
    r.watchEnd();
    rfid::Reader bad("sim://collision");
    bad.watchBegin();
    CHECK(bad.waitEvent().kind==RFID_READER_CONNECTED);
    auto e=bad.waitEvent();
    CHECK(e.kind==RFID_READER_ERROR && e.error==RFID_COLLISION);
    CHECK(!bad.waitEvent(100).kind);
    rfid_handle h{};
    CHECK(!rfid_open("sim://",&h));
    rfid_poll_v1 first{20,3,4},second{35,5,6},value{};
    CHECK(!rfid_poll_apply_v1(h,&first) && !rfid_config_save(h));
    for (int i=0;i<260;i++) {
        CHECK(!rfid_poll_apply_v1(h,&second) && !rfid_sim_cut_after(h,i));
        CHECK(rfid_config_save(h)==RFID_STORAGE);
        CHECK(!rfid_reboot(h) && !rfid_poll_get_v1(h,&value));
        CHECK(value.interval_10ms==20 && value.insert_count==3 && value.remove_count==4);
    }
    rfid_close(h);
}
