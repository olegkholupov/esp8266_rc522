#include "rfid.h"
#include <stdio.h>
#include <string.h>
#define CHECK(x) do { if (!(x)) { fprintf(stderr,"Failed: %s\n",#x); return 1; } } while (0)

int main(void) {
    rfid_handle classic;
    uint8_t key[6]={255,255,255,255,255,255}, wrong[6]={0}, data[16];
    rfid_dump_v1 dump;
    uint8_t value[16]={1,0,0,0,254,255,255,255,1,0,0,0,4,251,4,251};
    CHECK(!rfid_open("sim://",&classic));
    CHECK(rfid_classic_increment(classic,4,1)==RFID_NEED_AUTH);
    CHECK(!rfid_scan_v1(classic,&dump.card));
    CHECK(!rfid_classic_auth(classic,4,RFID_KEY_A,key));
    CHECK(rfid_classic_restore(classic,4)==RFID_DENIED);
    CHECK(!rfid_scan_v1(classic,&dump.card));
    CHECK(!rfid_classic_auth(classic,4,RFID_KEY_A,key));
    CHECK(!rfid_classic_write(classic,4,value));
    CHECK(rfid_classic_transfer(classic,7)==RFID_DENIED);
    CHECK(rfid_classic_increment(classic,0,1)==RFID_DENIED);
    CHECK(!rfid_classic_increment(classic,4,65536));
    CHECK(!rfid_classic_transfer(classic,4));
    CHECK(rfid_classic_transfer(classic,4)==RFID_NEED_AUTH);
    CHECK(!rfid_scan_v1(classic,&dump.card));
    CHECK(!rfid_classic_auth(classic,4,RFID_KEY_A,key));
    CHECK(!rfid_classic_read(classic,4,data) && data[2]==1 && data[6]==254 && data[10]==1);
    CHECK(!rfid_classic_decrement(classic,4,65538));
    CHECK(!rfid_classic_transfer(classic,4));
    CHECK(!rfid_classic_restore(classic,4));
    CHECK(!rfid_classic_transfer(classic,5));
    CHECK(!rfid_classic_read(classic,5,data));
    CHECK(data[0]==255 && data[3]==255 && data[4]==0 && data[12]==4);
    CHECK(!rfid_classic_restore(classic,4));
    CHECK(rfid_classic_transfer(classic,8)==RFID_NEED_AUTH);
    rfid_close(classic);
    CHECK(!rfid_open("sim://uid7",&classic));
    CHECK(rfid_classic_read(classic,0,data)==RFID_NEED_AUTH);
    CHECK(!rfid_scan_v1(classic,&dump.card));
    CHECK(rfid_classic_auth(classic,0,RFID_KEY_A,wrong)==RFID_AUTH_FAILED);
    CHECK(!rfid_classic_dump_v1(classic,RFID_KEY_A,key,&dump));
    CHECK(dump.count==64 && dump.data[63][15]==63 && dump.status[63]==0);
    CHECK(rfid_classic_read(classic,0,data)==RFID_NEED_AUTH);
    CHECK(rfid_classic_dump_v1(classic,RFID_KEY_B,wrong,&dump)==RFID_PARTIAL);
    CHECK(dump.status[63]==RFID_AUTH_FAILED && dump.data[63][15]==0);
    rfid_close(classic);
    const char *ports[]={"sim://","sim://nak1","sim://nak2","sim://lost-ack"};
    const int expected[]={0,RFID_DENIED,RFID_DENIED,RFID_CARD_TIMEOUT};
    for (int i=0;i<4;i++) {
        uint8_t original[16], pattern[16]={1,2,3,4,5};
        CHECK(!rfid_open(ports[i],&classic));
        CHECK(rfid_classic_write(classic,4,pattern)==RFID_NEED_AUTH);
        CHECK(!rfid_scan_v1(classic,&dump.card));
        CHECK(!rfid_classic_auth(classic,4,RFID_KEY_A,key));
        CHECK(!rfid_classic_read(classic,4,original));
        CHECK(rfid_classic_write(classic,0,pattern)==RFID_DENIED);
        CHECK(rfid_classic_write(classic,7,pattern)==RFID_DENIED);
        CHECK(rfid_classic_write(classic,143,pattern)==RFID_DENIED);
        CHECK(rfid_classic_write(classic,4,pattern)==expected[i]);
        CHECK(!rfid_scan_v1(classic,&dump.card));
        CHECK(!rfid_classic_auth(classic,4,RFID_KEY_A,key));
        CHECK(!rfid_classic_read(classic,4,data));
        CHECK(!memcmp(data,(i==0 || i==3) ? pattern : original,16));
        if (!i) {
            CHECK(!rfid_classic_write(classic,4,original));
            CHECK(!rfid_classic_read(classic,4,data));
            CHECK(!memcmp(data,original,16));
        }
        rfid_close(classic);
    }
    static const struct { const char *port; int status, length; } cases[]={
        {"sim://",0,4},{"sim://uid7",0,7},{"sim://uid10",0,10},
        {"sim://empty",RFID_NO_CARD,0},{"sim://collision",RFID_COLLISION,0},
        {"sim://missing",RFID_READER_MISSING,0},{"sim://io",RFID_BUS_ERROR,0},
        {"sim://silent",RFID_CARD_TIMEOUT,0},{"sim://bcc",RFID_BAD_FRAME,0},
        {"sim://crc",RFID_BAD_FRAME,0}
    };
    for (unsigned i=0;i<sizeof cases/sizeof cases[0];i++) {
        rfid_handle r;
        CHECK(!rfid_open(cases[i].port,&r));
        CHECK(rfid_scan_v1(r,NULL)==RFID_INVALID);
        for (int j=0;j<2;j++) {
            rfid_card_v1 c={0};
            CHECK(rfid_scan_v1(r,&c)==cases[i].status);
            CHECK(c.length==cases[i].length);
            if (c.length) {
                CHECK(c.sak==8 && c.atqa[1]==0);
                for (int k=0;k<c.length;k++) CHECK(c.uid[k]==k+1);
            }
            CHECK(!rfid_ping(r));
        }
        rfid_close(r);
    }
    return 0;
}
