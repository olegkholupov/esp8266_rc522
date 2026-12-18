#include "rfid.h"
#include <stdio.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr,"Line %d: %s\n",__LINE__,#x); return 1; } } while (0)

int main(void) {
    const char *profiles[]={"sim://ultralight","sim://ul11","sim://ul21",
                            "sim://ntag213","sim://ntag215","sim://ntag216"};
    const unsigned last[]={15,15,35,39,129,225};
    const uint8_t sizes[]={0,11,14,15,17,19};
    rfid_handle r;
    rfid_card_v1 card;
    rfid_type2_info_v1 info;
    uint8_t a[904], b[904], sig[32], pack[2], pwd[]={1,2,3,4};
    uint32_t counter;
    for (unsigned i=0;i<6;i++) {
        unsigned end=last[i], pages=end-3;
        CHECK(!rfid_open(profiles[i],&r));
        CHECK(!rfid_scan_v1(r,&card) && card.length==7 && card.sak==0);
        CHECK(!rfid_type2_info(r,i==0,&info));
        CHECK(info.last_page==end && info.version[6]==sizes[i]);
        CHECK(!rfid_type2_read(r,4,pages,0,a,sizeof a));
        CHECK(rfid_type2_read(r,4,pages,0,b,pages*4-1)==RFID_INVALID);
        CHECK(rfid_type2_read(r,end,2,0,b,sizeof b)==RFID_DENIED);
        CHECK(rfid_type2_write(r,3,pwd)==RFID_DENIED);
        CHECK(rfid_type2_write(r,end+1,pwd)==RFID_DENIED);
        if (i) {
            CHECK(!rfid_type2_read(r,4,pages,1,b,sizeof b));
            CHECK(!memcmp(a,b,pages*4));
            CHECK(!rfid_type2_counter(r,2,&counter) && counter==0x123456);
            CHECK(!rfid_type2_signature(r,sig) && sig[31]==31);
        } else CHECK(rfid_type2_read(r,4,1,1,b,sizeof b)==RFID_DENIED);
        CHECK(!rfid_type2_write(r,end,pwd));
        CHECK(!rfid_scan_v1(r,&card));
        CHECK(rfid_type2_write(r,end,pwd)==RFID_DENIED);
        CHECK(!rfid_type2_info(r,i==0,&info));
        CHECK(!rfid_type2_read(r,end,1,0,b,sizeof b) && !memcmp(b,pwd,4));
        CHECK(!rfid_type2_write(r,end,a+4*(pages-1)));
        CHECK(!rfid_type2_read(r,4,pages,0,b,sizeof b) && !memcmp(a,b,pages*4));
        rfid_close(r);
    }
    CHECK(!rfid_open("sim://ntag213-protected",&r));
    CHECK(!rfid_scan_v1(r,&card) && !rfid_type2_info(r,0,&info));
    CHECK(rfid_type2_read(r,4,1,0,a,4)==RFID_DENIED);
    CHECK(!rfid_scan_v1(r,&card) && !rfid_type2_info(r,0,&info));
    CHECK(rfid_type2_auth(r,(uint8_t[4]){0},pack)==RFID_AUTH_FAILED);
    CHECK(!rfid_scan_v1(r,&card) && !rfid_type2_info(r,0,&info));
    CHECK(!rfid_type2_auth(r,pwd,pack) && pack[0]==0xab && pack[1]==0xcd);
    CHECK(!rfid_type2_read(r,4,1,0,a,4));
    rfid_close(r);
    CHECK(!rfid_open("sim://ntag213-crc",&r));
    CHECK(!rfid_scan_v1(r,&card) && rfid_type2_info(r,0,&info)==RFID_BAD_FRAME);
    rfid_close(r);
    CHECK(!rfid_open("sim://uid7",&r));
    CHECK(!rfid_scan_v1(r,&card) && rfid_type2_info(r,0,&info)==RFID_WRONG_CARD);
    rfid_close(r);
    return 0;
}
