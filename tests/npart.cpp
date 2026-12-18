#include "rfid.hpp"
#include <cstdio>
#include <cstring>

#define CHECK(test) do { if (!(test)) {std::fprintf(stderr,"Failure line %d\n",__LINE__);return 1;} } while(0)
int main() {
    rfid_handle h=nullptr;
    CHECK(!rfid_open("sim://",&h));
    rfid_config_v1 cfg{},original{};
    rfid_npart_v1 st{};
    CHECK(!rfid_config_get_v1(h,&original));
    CHECK(!rfid_config_status_v1(h,&st) && !st.valid_mask && !st.generation);
    uint8_t mask,on;
    CHECK(!rfid_led_get(h,&mask,&on) && mask==63);
    CHECK(rfid_config_apply_led_v1(h,&original,64)==RFID_CONFIG_INVALID);
    CHECK(!rfid_config_apply_led_v1(h,&original,0));
    CHECK(!rfid_config_status_v1(h,&st) && st.flags==RFID_DIRTY);
    CHECK(!rfid_led_get(h,&mask,&on) && !mask && !on);
    CHECK(!rfid_config_reload(h) && !rfid_led_get(h,&mask,&on) && mask==63);
    CHECK(!rfid_config_apply_led_v1(h,&original,17));
    cfg=original;
    cfg.irq=16;
    CHECK(rfid_config_apply_v1(h,&cfg)==RFID_CONFIG_INVALID);
    cfg=original;
    cfg.reset=cfg.cs;
    CHECK(rfid_config_validate_v1(h,&cfg)==RFID_CONFIG_INVALID);
    cfg=original;
    cfg.gain=9;
    CHECK(rfid_config_apply_v1(h,&cfg)==RFID_CONFIG_INVALID);
    rfid_identity_v1 id={"TEST-01","ESP-RC","1","LAB","2026-02-29"};
    CHECK(rfid_factory_provision_v1(h,0,&id)==RFID_CONFIG_INVALID);
    id.date[9]='8';
    CHECK(rfid_factory_provision_v1(h,1,&id)==RFID_CONFIG_INVALID);
    CHECK(!rfid_factory_provision_v1(h,0,&id));
    CHECK(rfid_factory_provision_v1(h,0,&id)==RFID_FACTORY_LOCKED);
    cfg=original;
    cfg.gain=3;
    CHECK(!rfid_config_apply_v1(h,&cfg) && !rfid_config_save(h) && !rfid_config_save(h));
    CHECK(!rfid_config_status_v1(h,&st) && st.generation==1 && st.slot==1);
    // Interrupt every byte of the inactive slot, including each byte of the marker.
    for (int i=0;i<260;i++) {
        cfg.gain=7;
        CHECK(!rfid_config_apply_led_v1(h,&cfg,0) && !rfid_sim_cut_after(h,i));
        CHECK(rfid_config_save(h)==RFID_STORAGE);
        CHECK(!rfid_reboot(h) && !rfid_config_get_v1(h,&cfg) && cfg.gain==3);
        CHECK(!rfid_led_get(h,&mask,&on) && mask==17);
        CHECK(!rfid_config_status_v1(h,&st) && st.slot==1 && st.generation==1);
    }
    cfg.gain=4;
    cfg.irq=255;
    cfg.spi_mhz=2;
    CHECK(!rfid_config_apply_v1(h,&cfg) && !rfid_config_save(h));
    CHECK(!rfid_config_status_v1(h,&st) && st.slot==2 && st.generation==2 && st.flags==RFID_REBOOT_REQUIRED);
    CHECK(!rfid_reboot(h) && !rfid_config_status_v1(h,&st) && !st.flags && st.valid_mask==7);
    CHECK(!rfid_sim_corrupt_slot(h,2) && !rfid_reboot(h));
    CHECK(!rfid_config_get_v1(h,&cfg) && cfg.gain==3);
    CHECK(!rfid_sim_corrupt_slot(h,1) && !rfid_reboot(h));
    CHECK(!rfid_config_get_v1(h,&cfg) && !std::memcmp(&cfg,&original,sizeof cfg));
    rfid_factory_v1 factory{};
    CHECK(!rfid_factory_get_v1(h,&factory) && !std::memcmp(&id,&factory.identity,sizeof id));
    CHECK(!rfid_sim_corrupt_slot(h,0) && !rfid_reboot(h));
    CHECK(!rfid_config_status_v1(h,&st) && !st.valid_mask);
    CHECK(rfid_factory_provision_v1(h,0,&id)==RFID_FACTORY_LOCKED);
    rfid_close(h);
    for (int cut=0;cut<260;++cut) {
        CHECK(!rfid_open("sim://",&h));
        CHECK(!rfid_sim_cut_after(h,cut));
        CHECK(rfid_factory_provision_v1(h,0,&id)==RFID_STORAGE);
        CHECK(!rfid_reboot(h) && !rfid_config_status_v1(h,&st) && !st.valid_mask);
        CHECK(!rfid_factory_provision_v1(h,0,&id));
        CHECK(!rfid_reboot(h) && !rfid_factory_get_v1(h,&factory));
        CHECK(!std::memcmp(&id,&factory.identity,sizeof id));
        rfid_close(h);
    }
    rfid::Reader r("sim://");
    auto value=r.config();
    value.gain=2;
    r.validateConfig(value);
    r.applyConfig(value);
    r.reloadConfig();
    CHECK(r.config().gain==255);
    r.resetConfig();
    CHECK(r.factory().board_lo==1 && !r.configStatus().flags);
}
