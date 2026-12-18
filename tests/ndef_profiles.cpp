#include "rfid.hpp"
#include <cstring>
#include <cstdio>
#define CHECK(x) do { if (!(x)) {std::fprintf(stderr,"Failure line %d\n",__LINE__);return 1;} } while(0)
using R=rfid::Reader;
rfid_ndef_input_v1 item(uint8_t kind,const std::string &data,const std::string &extra={}) {
    rfid_ndef_input_v1 v{};
    v.kind=kind;
    v.size=data.size(); v.extra_size=extra.size();
    std::memcpy(v.data,data.data(),v.size);
    std::memcpy(v.extra,extra.data(),v.extra_size);
    return v;
}
int main() {
    auto title=item(RFID_NDEF_TEXT,"Example","en");
    auto uri=item(RFID_NDEF_URI,"https://example.org/");
    auto nested=R::buildNdef({uri,title});
    auto poster=item(RFID_NDEF_POSTER,std::string(nested.begin(),nested.end()));
    auto mime=item(RFID_NDEF_MIME,std::string(256,'\0'),"application/octet-stream");
    mime.id_size=2; mime.id[1]=7;
    auto card=item(RFID_NDEF_VCARD,"BEGIN:VCARD\r\nVERSION:4.0\r\nFN:Example\r\nEND:VCARD\r\n");
    auto wifi=item(RFID_NDEF_WIFI,"Lab","example-only");
    auto bt=item(RFID_NDEF_BLUETOOTH,std::string("\x02\x01\x02\x03\x04\x05",6),"Reader");
    auto raw=R::buildNdef({title,uri,mime,card,wifi,bt,poster});
    R r("sim://ntag216");
    r.identify();
    r.writeNdef(raw);
    auto msg=r.readNdef();
    CHECK(msg.raw==raw && msg.records.size()==7);
    for (unsigned i=0;i<7;i++) CHECK(msg.records[i].kind==i+1);
    auto &m=msg.records[2];
    CHECK(m.id_len==2 && raw[m.id_offset+1]==7 && m.payload_len==256);
    CHECK(msg.records[4].text_len==3 && !std::memcmp(msg.records[4].text,"Lab",3));
    CHECK(msg.records[5].text_len==6 && raw[msg.records[5].payload_offset+2]==5);
    CHECK(msg.records[6].text_len==uri.size);
    // Compare the wire payloads independently of the profile decoder.
    const uint8_t expectedBt[]={16,0,5,4,3,2,1,2,7,9,'R','e','a','d','e','r'};
    CHECK(msg.records[5].payload_len==sizeof expectedBt);
    CHECK(!std::memcmp(raw.data()+msg.records[5].payload_offset,expectedBt,sizeof expectedBt));
    const uint8_t expectedWifi[]={
        0x10,0x0e,0,50, 0x10,0x26,0,1,1, 0x10,0x45,0,3,'L','a','b',
        0x10,3,0,2,0,32, 0x10,0x0f,0,2,0,8,
        0x10,0x27,0,12,'e','x','a','m','p','l','e','-','o','n','l','y',
        0x10,0x20,0,6,255,255,255,255,255,255};
    CHECK(msg.records[4].payload_len==sizeof expectedWifi);
    CHECK(!std::memcmp(raw.data()+msg.records[4].payload_offset,expectedWifi,sizeof expectedWifi));
    const std::vector<uint8_t> expectedPair={0x91,1,4,'T',2,'e','n','a',0x51,1,2,'U',0,'b'};
    CHECK(R::buildNdef({item(RFID_NDEF_TEXT,"a","en"),item(RFID_NDEF_URI,"b")})==expectedPair);
    rfid_ndef_record_v1 rec{};
    CHECK(!rfid_ndef_decode_v1(raw.data(),raw.size(),2,&rec) && rec.kind==RFID_NDEF_RAW);
    for (auto v : {item(RFID_NDEF_MIME,"x","bad"),item(RFID_NDEF_WIFI,"ssid","short"),
                   item(RFID_NDEF_BLUETOOTH,"short"),item(RFID_NDEF_VCARD,"garbage"),
                   item(RFID_NDEF_POSTER,"invalid"),item(RFID_NDEF_URI,std::string(888,'a'))}) {
        try { R::buildNdef({v}); return 2; } catch (const rfid::Error &) {}
    }
    auto duplicate=R::buildNdef({uri,uri});
    try { R::buildNdef({item(RFID_NDEF_POSTER,std::string(duplicate.begin(),duplicate.end()))}); return 3; }
    catch (const rfid::Error &e) { CHECK(e.code==RFID_NDEF_MALFORMED); }
    for (unsigned i : {4,5}) {
        auto damaged=raw;
        damaged[msg.records[i].payload_offset+(i==4 ? 2 : 1)]=255;
        CHECK(rfid_ndef_decode_v2(damaged.data(),damaged.size(),i,&rec)==RFID_NDEF_MALFORMED);
    }
    uint8_t dst[2]={42,42};
    uint16_t len=9;
    CHECK(rfid_ndef_build_v1(&uri,1,dst,2,&len)==RFID_NDEF_SPACE && !len && dst[0]==42);
}
