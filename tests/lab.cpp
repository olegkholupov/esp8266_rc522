#include "rfid.hpp"
#include <cstdio>
#include <cstring>
#define CHECK(x) do { if (!(x)) {std::fprintf(stderr,"Failed at %d: %s\n",__LINE__,#x);return 1;} } while(0)
int main(int argc,char **argv) {
    CHECK(argc<=2);
    rfid_handle h=nullptr;
    CHECK(!rfid_open(argc==2 ? argv[1] : "sim://",&h));
    rfid_info_v1 info{};
    CHECK(!rfid_get_info_v1(h,&info) && info.minor==15);
    uint8_t bytes[64],out[64],value;
    CHECK(rfid_diag_snapshot(h,out)==RFID_LAB_SESSION);
    CHECK(!rfid_diag_begin(h));
    CHECK(rfid_diag_begin(h)==RFID_LAB_BUSY);
    CHECK(rfid_reset(h,&value)==RFID_LAB_BUSY);
    CHECK(rfid_config_save(h)==RFID_LAB_BUSY);
    CHECK(!rfid_diag_keep(h) && !rfid_diag_snapshot(h,out));
    rfid_control_v1 s{};
    CHECK(!rfid_diag_control(h,RFID_LAB_STATUS,0,0,&s) && (s.tx&3)==3);
    CHECK(rfid_diag_control(h,RFID_LAB_START,4096,1,&s)==RFID_LAB_DENIED);
    CHECK(rfid_diag_control(h,RFID_LAB_START,1,0,&s)==RFID_LAB_DENIED);
    CHECK(rfid_diag_control(h,RFID_LAB_ENABLE,128,0,&s)==RFID_LAB_DENIED);
    CHECK(rfid_diag_control(h,RFID_LAB_CLEAR,1,2,&s)==RFID_LAB_DENIED);
    CHECK(!rfid_diag_control(h,RFID_LAB_RF,0,0,&s) && !(s.tx&3));
    CHECK(!rfid_diag_control(h,RFID_LAB_RF,1,0,&s) && (s.tx&3)==3);
    CHECK(!rfid_diag_control(h,RFID_LAB_ENABLE,1,0,&s));
    CHECK(!rfid_diag_control(h,RFID_LAB_START,1694,100,&s));
    for (int i=0;i<40 && !(s.com_irq&1);i++)
        CHECK(!rfid_diag_control(h,RFID_LAB_STATUS,0,0,&s));
    CHECK((s.com_irq&1) && !(s.status&8) && s.irq_active!=0);
    CHECK(!rfid_diag_control(h,RFID_LAB_CLEAR,1,0,&s) && !(s.com_irq&1) && s.irq_active!=1);
    CHECK(!rfid_diag_control(h,RFID_LAB_REPEAT,1694,100,&s) && (s.status&8));
    CHECK(!rfid_diag_control(h,RFID_LAB_STOP,0,0,&s) && !(s.status&8));
    CHECK(!rfid_diag_control(h,RFID_LAB_ENABLE,0,4,&s));
    uint16_t test_crc;
    CHECK(!rfid_diag_crc(h,(const uint8_t*)"abc",3,&test_crc));
    CHECK(!rfid_diag_control(h,RFID_LAB_STATUS,0,0,&s) && (s.div_irq&4) && s.irq_active!=0);
    CHECK(!rfid_diag_control(h,RFID_LAB_CLEAR,0,4,&s) && !(s.div_irq&4) && s.irq_active!=1);
    CHECK(!rfid_diag_trace_start(h));
    CHECK(!rfid_diag_fifo_write(h,(const uint8_t*)"abc",3));
    CHECK(!rfid_diag_fifo_read(h,bytes,3));
    for (int i=0;i<65;i++) CHECK(!rfid_diag_read(h,0x37,&value));
    rfid_trace_v1 trace{};
    CHECK(!rfid_diag_trace_stop(h,&trace) && trace.count==60 && trace.dropped==14);
    unsigned masked=0;
    for (auto &entry:trace.entries) if ((entry.address&63)==9) {
        CHECK(!entry.value);
        masked++;
    }
    CHECK(masked==6);
    uint8_t original=out[0x26],version=out[0x37];
    std::printf("Version %02X, RFCfg %02X\n",version,original);
    CHECK(rfid_diag_read(h,9,&value)==RFID_LAB_DENIED);
    CHECK(rfid_diag_read(h,0x25,&value)==RFID_LAB_DENIED);
    CHECK(!rfid_diag_read(h,0x1f,&value));
    CHECK(rfid_diag_modify(h,0x37,1,1,&value)==RFID_LAB_DENIED);
    CHECK(rfid_diag_modify(h,0x26,128,128,&value)==RFID_LAB_DENIED);
    CHECK(!rfid_diag_modify(h,0x26,0x10,(original^16)&16,&value) && value==(original^16));
    CHECK(!rfid_diag_modify(h,0x26,0x70,original&0x70,&value) && value==original);
    for (unsigned i=0;i<64;i++) bytes[i]=uint8_t(i*37);
    CHECK(!rfid_diag_flush(h) && !rfid_diag_fifo_write(h,bytes,64));
    CHECK(!rfid_diag_snapshot(h,out) && out[10]==64);
    CHECK(rfid_diag_fifo_write(h,bytes,1)==RFID_LAB_FIFO);
    uint16_t crc=0;
    CHECK(rfid_diag_crc(h,bytes,64,&crc)==RFID_LAB_FIFO);
    CHECK(!rfid_diag_fifo_read(h,out,17) && !rfid_diag_fifo_read(h,out+17,47));
    CHECK(!std::memcmp(out,bytes,64));
    CHECK(rfid_diag_fifo_read(h,out,1)==RFID_LAB_FIFO);
    uint8_t v[]={0x30,0x04};
    CHECK(!rfid_diag_crc(h,v,2,&crc) && crc==0xee26);
    std::printf("FIFO 64 OK, CRC-A %04X\n",crc);
    CHECK(!rfid_diag_crc(h,bytes,64,&crc));
    rfid_selftest_v1 self{};
    int rc=rfid_diag_selftest(h,&self);
    std::printf("Self-Test rc=%x verdict=%u\n",rc,self.verdict);
    if (!rc) {
        for (auto b:self.signature) std::printf("%02X",b);
        std::puts("");
    }
    if (argc==1) CHECK(!rc && self.verdict==RFID_TEST_PASS);
    for (unsigned speed:{1,2,4,8}) {
        rfid_spi_v1 stats{};
        CHECK(!rfid_diag_spi(h,speed,1024,&stats));
        std::printf("%u MHz: %u errors / %u; min/avg/max %u/%.2f/%u us\n",speed,stats.errors,
            stats.samples,stats.min_us,stats.total_us/double(stats.samples),stats.max_us);
        CHECK(stats.samples==1024 && !stats.errors);
    }
    CHECK(!rfid_diag_end(h) && !rfid_reset(h,&value) && value==version);
    rfid_close(h);
    if (argc==2) return rc || self.verdict>=RFID_TEST_FAIL;
    for (auto port:{"sim://lab82","sim://lab-bad","sim://lab-timeout"}) {
        rfid::Reader r(port);
        r.labBegin();
        if (!std::strcmp(port,"sim://lab-timeout")) {
            try {r.selfTest();return 2;} catch(const rfid::Error &e) {CHECK(e.code==RFID_LAB_TIMEOUT);}
            try {r.crcA(v,2);return 3;} catch(const rfid::Error &e) {CHECK(e.code==RFID_LAB_TIMEOUT);}
        } else {
            auto result=r.selfTest();
            CHECK(result.verdict==(result.version==0x82 ? RFID_TEST_UNKNOWN : RFID_TEST_FAIL));
        }
        r.labEnd();
        CHECK(r.reset());
    }
}
