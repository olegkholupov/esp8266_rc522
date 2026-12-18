#include "rfid.h"
#include <stdio.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr,"Line %d: %s\n",__LINE__,#x); return 1; } } while (0)
int main(void) {
    rfid_ndef_record_v1 r;
    const uint8_t multi[]={
        0x99,1,5,1,'T','a',2,'r','u',0xd0,0x90,
        0x51,1,4,'U',4,'a','.','b'};
    CHECK(!rfid_ndef_decode_v1(multi,sizeof multi,0,&r));
    CHECK(r.kind==RFID_NDEF_TEXT && r.count==2 && !strcmp(r.language,"ru"));
    CHECK(r.id_len==1 && multi[r.id_offset]=='a' && r.text_len==2);
    CHECK(!rfid_ndef_decode_v1(multi,sizeof multi,1,&r));
    CHECK(r.kind==RFID_NDEF_URI && r.text_len==11 && !memcmp(r.text,"https://a.b",11));
    for (unsigned i=0;i<sizeof multi;i++)
        CHECK(rfid_ndef_decode_v1(multi,i,0,&r)==RFID_NDEF_MALFORMED);
    uint8_t unicode[]={0xd1,1,9,'T',0x82,'e','n',0xff,0xfe,0x3d,0xd8,0x00,0xde};
    CHECK(!rfid_ndef_decode_v1(unicode,sizeof unicode,0,&r));
    CHECK(r.text_len==4 && !memcmp(r.text,"\xf0\x9f\x98\x80",4));
    unicode[12]=0;
    CHECK(rfid_ndef_decode_v1(unicode,sizeof unicode,0,&r)==RFID_NDEF_MALFORMED);
    const uint8_t invalid[]={0xd1,1,3,'T',0,0xc0,0x80};
    CHECK(rfid_ndef_decode_v1(invalid,sizeof invalid,0,&r)==RFID_NDEF_MALFORMED);
    uint8_t raw[]={0xc2,3,0,0,0,1,'a','/','b',42};
    CHECK(!rfid_ndef_decode_v1(raw,sizeof raw,0,&r));
    CHECK(r.kind==RFID_NDEF_RAW && raw[r.payload_offset]==42);
    raw[2]=255;
    CHECK(rfid_ndef_decode_v1(raw,sizeof raw,0,&r)==RFID_NDEF_MALFORMED);
    raw[0]|=32;
    CHECK(rfid_ndef_decode_v1(raw,sizeof raw,0,&r)==RFID_NDEF_UNSUPPORTED);

    rfid_handle h;
    rfid_card_v1 card;
    rfid_type2_info_v1 info;
    uint8_t buf[RFID_NDEF_MAX];
    uint16_t len;
    const char *profiles[]={"sim://blank-ultralight","sim://blank-ul11","sim://blank-ul21",
        "sim://blank-ntag213","sim://blank-ntag215","sim://blank-ntag216",
        "sim://factory-ntag213","sim://factory-ntag215","sim://factory-ntag216"};
    const uint8_t sizes[]={6,6,16,18,62,109,18,62,109};
    for (unsigned i=0;i<9;i++) {
        CHECK(!rfid_open(profiles[i],&h));
        CHECK(!rfid_scan_v1(h,&card) && !rfid_type2_info(h,i==0,&info));
        CHECK(rfid_type2_write(h,3,buf)==RFID_DENIED);
        if (i<6) CHECK(rfid_ndef_format_v1(h,0)==RFID_NDEF_CC_REQUIRED);
        CHECK(!rfid_ndef_format_v1(h,i<6));
        CHECK(!rfid_ndef_format_v1(h,0));
        CHECK(!rfid_type2_read(h,3,3,0,buf,sizeof buf));
        CHECK(buf[0]==225 && buf[1]==16 && buf[2]==sizes[i] && !buf[3]);
        CHECK(rfid_ndef_read_v1(h,buf,sizeof buf,&len)==RFID_NDEF_ABSENT);
        CHECK(!rfid_ndef_write_uri_v1(h,"https://example.org"));
        CHECK(!rfid_scan_v1(h,&card) && !rfid_type2_info(h,i==0,&info));
        CHECK(rfid_ndef_format_v1(h,1)==RFID_NDEF_NOT_EMPTY);
        CHECK(!rfid_ndef_read_v1(h,buf,sizeof buf,&len));
        CHECK(!rfid_ndef_decode_v1(buf,len,0,&r) && r.kind==RFID_NDEF_URI);
        if (sizes[i]==18) {
            CHECK(!rfid_type2_read(h,4,2,0,buf,sizeof buf));
            CHECK(!memcmp(buf,"\x01\x03\xa0\x0c\x34",5));
        }
        rfid_close(h);
    }
    CHECK(!rfid_open("sim://blank-ntag215",&h));
    CHECK(!rfid_scan_v1(h,&card) && !rfid_type2_info(h,0,&info));
    CHECK(!rfid_type2_write(h,129,(uint8_t[]){1,2,3,4}));
    CHECK(rfid_ndef_format_v1(h,1)==RFID_NDEF_NOT_EMPTY);
    CHECK(!rfid_type2_read(h,3,1,0,buf,sizeof buf) && !buf[0]);
    rfid_close(h);
    CHECK(!rfid_open("sim://ntag216",&h));
    CHECK(!rfid_scan_v1(h,&card) && !rfid_type2_info(h,0,&info));
    CHECK(rfid_ndef_read_v1(h,buf,1,&len)==RFID_INVALID && !len);
    CHECK(!rfid_ndef_read_v1(h,buf,sizeof buf,&len) && len==12);
    CHECK(!rfid_ndef_decode_v1(buf,len,0,&r) && !memcmp(r.text,"Hello",5));
    uint8_t before[888], after[888], original[12];
    memcpy(original,buf,len);
    CHECK(!rfid_type2_read(h,4,222,1,before,sizeof before));
    CHECK(rfid_ndef_write_v1(h,invalid,sizeof invalid)==RFID_NDEF_MALFORMED);
    uint8_t long_text[870];
    memset(long_text,'x',sizeof long_text);
    CHECK(rfid_ndef_write_text_v1(h,"en",long_text,870)==RFID_NDEF_SPACE);
    CHECK(!rfid_type2_read(h,4,222,1,after,sizeof after) && !memcmp(before,after,888));
    CHECK(!rfid_ndef_write_v1(h,multi,sizeof multi));
    CHECK(!rfid_ndef_read_v1(h,buf,sizeof buf,&len) && len==sizeof multi && !memcmp(buf,multi,len));
    for (unsigned n=247;n<=256;n++) {
        CHECK(!rfid_ndef_write_text_v1(h,"en",long_text,n));
        CHECK(!rfid_ndef_read_v1(h,buf,sizeof buf,&len));
        CHECK(!rfid_ndef_decode_v1(buf,len,0,&r) && r.text_len==n && !memcmp(r.text,long_text,n));
    }
    CHECK(!rfid_ndef_write_v1(h,original,sizeof original));
    CHECK(!rfid_type2_read(h,4,222,1,after,sizeof after) && !memcmp(before,after,888));
    uint8_t sentinel[]={1,2,3,4};
    CHECK(!rfid_type2_write(h,8,sentinel));
    CHECK(rfid_ndef_write_v1(h,multi,sizeof multi)==RFID_NDEF_SPACE);
    CHECK(!rfid_type2_read(h,8,1,0,after,sizeof after) && !memcmp(after,sentinel,4));
    // Exercise extended TLV length and a 256-byte non-short record on a virtual tag.
    uint8_t pages[268]={3,255,1,6,0xc5,0,0,0,1,0};
    pages[266]=0xfe;
    for (unsigned i=0;i<sizeof pages;i+=4)
        CHECK(!rfid_type2_write(h,4+i/4,pages+i));
    CHECK(!rfid_ndef_read_v1(h,buf,sizeof buf,&len) && len==262);
    CHECK(!rfid_ndef_decode_v1(buf,len,0,&r) && r.payload_len==256);
    pages[2]=255;
    CHECK(!rfid_type2_write(h,4,pages));
    CHECK(rfid_ndef_read_v1(h,buf,sizeof buf,&len)==RFID_NDEF_MALFORMED);
    pages[0]=0xfe;
    CHECK(!rfid_type2_write(h,4,pages));
    CHECK(rfid_ndef_read_v1(h,buf,sizeof buf,&len)==RFID_NDEF_ABSENT);
    rfid_close(h);
    return 0;
}
