#include "rfid.h"
#include <cstring>

namespace {
constexpr uint8_t lock213[]={1,3,0xa0,0x0c,0x34};
constexpr auto bad = RFID_NDEF_MALFORMED;
constexpr auto unsupported = RFID_NDEF_UNSUPPORTED;

bool valid_utf8(const uint8_t *p, unsigned n) {
    for (unsigned i=0;i<n;) {
        unsigned b=p[i++];
        if (b<128) continue;
        if (b<0xc2 || b>0xf4) return false;
        unsigned extra=b<0xe0 ? 1 : b<0xf0 ? 2 : 3;
        if (extra>n-i) return false;
        if ((b==0xe0 && p[i]<0xa0) || (b==0xed && p[i]>=0xa0) ||
            (b==0xf0 && p[i]<0x90) || (b==0xf4 && p[i]>=0x90)) return false;
        while (extra--) if ((p[i++]&0xc0)!=0x80) return false;
    }
    return true;
}

bool utf16(const uint8_t *p, unsigned n, rfid_ndef_record_v1 &r) {
    if (n%2) return false;
    bool le=n>=2 && p[0]==0xff && p[1]==0xfe;
    unsigned i=le || (n>=2 && p[0]==0xfe && p[1]==0xff) ? 2 : 0;
    auto word=[&](unsigned j) { return unsigned((p[j+le]<<8)|p[j+!le]); };
    while (i<n) {
        unsigned cp=word(i);
        i+=2;
        if (cp>=0xd800 && cp<=0xdbff) {
            if (i==n || word(i)<0xdc00 || word(i)>0xdfff) return false;
            cp=0x10000+((cp-0xd800)<<10)+word(i)-0xdc00;
            i+=2;
        } else if (cp>=0xdc00 && cp<=0xdfff) return false;
        unsigned len=cp<128 ? 1 : cp<2048 ? 2 : cp<65536 ? 3 : 4;
        if (r.text_len+len>sizeof r.text) return false;
        auto out=r.text+r.text_len;
        r.text_len+=len;
        for (unsigned j=len-1;j;j--) {
            out[j]=0x80|(cp&63);
            cp>>=6;
        }
        out[0]=cp|(len==1 ? 0 : len==2 ? 0xc0 : len==3 ? 0xe0 : 0xf0);
    }
    return true;
}

int decode(const uint8_t *msg, rfid_ndef_record_v1 &r) {
    if (r.tnf!=1 || r.type_len!=1) return 0;
    uint8_t type=msg[r.type_offset];
    if (type!='T' && type!='U') return 0;
    auto p=msg+r.payload_offset;
    unsigned n=r.payload_len;
    if (!n) return bad;
    unsigned code=*p++;
    --n;
    if (type=='T') {
        unsigned lang=code&63;
        if ((code&64) || lang>n) return bad;
        for (unsigned j=0;j<lang;j++) {
            auto c=p[j];
            if (!(('a'<=c && c<='z') || ('A'<=c && c<='Z') ||
                  ('0'<=c && c<='9') || c=='-')) return bad;
        }
        std::memcpy(r.language,p,lang);
        r.kind=RFID_NDEF_TEXT;
        p+=lang;
        n-=lang;
        if (code&128) return utf16(p,n,r) ? 0 : int(bad);
    } else {
        static constexpr const char *prefix[]={
            "","http://www.","https://www.","http://","https://","tel:","mailto:",
            "ftp://anonymous:anonymous@","ftp://ftp.","ftps://","sftp://","smb://",
            "nfs://","ftp://","dav://","news:","telnet://","imap:","rtsp://","urn:",
            "pop:","sip:","sips:","tftp:","btspp://","btl2cap://","btgoep://",
            "tcpobex://","irdaobex://","file://","urn:epc:id:","urn:epc:tag:",
            "urn:epc:pat:","urn:epc:raw:","urn:epc:","urn:nfc:"};
        if (code>=sizeof prefix/sizeof *prefix) return unsupported;
        r.kind=RFID_NDEF_URI;
        r.text_len=static_cast<uint16_t>(std::strlen(prefix[code]));
        std::memcpy(r.text,prefix[code],r.text_len);
    }
    if (!valid_utf8(p,n) || r.text_len+n>sizeof r.text) return bad;
    std::memcpy(r.text+r.text_len,p,n);
    r.text_len+=n;
    return 0;
}
}

int32_t rfid_ndef_decode_v1(const uint8_t *msg, uint32_t size, uint16_t index,
                            rfid_ndef_record_v1 *out) {
    if (!msg || !out || size>RFID_NDEF_MAX) return RFID_INVALID;
    *out={};
    unsigned pos=0, count=0;
    rfid_ndef_record_v1 selected{};
    while (pos<size) {
        if (size-pos<3) return bad;
        rfid_ndef_record_v1 r{};
        unsigned flags=msg[pos++];
        if (bool(flags&128)!=(count==0)) return bad;
        if (flags&32) return unsupported;
        r.tnf=flags&7;
        r.type_len=msg[pos++];
        unsigned bytes=flags&16 ? 1 : 4;
        if (size-pos<bytes) return bad;
        uint32_t len=0;
        while (bytes--) len=(len<<8)|msg[pos++];
        if (flags&8) {
            if (pos==size) return bad;
            r.id_len=msg[pos++];
        }
        if (r.tnf>=6 || (!r.tnf && (r.type_len || len || (flags&8))) ||
            (r.tnf==5 && r.type_len) || (r.tnf>0 && r.tnf<5 && !r.type_len)) return bad;
        r.type_offset=pos;
        pos+=r.type_len;
        r.id_offset=pos;
        pos+=r.id_len;
        if (pos>size || len>size-pos) return bad;
        r.payload_offset=pos;
        r.payload_len=static_cast<uint16_t>(len);
        pos+=len;
        if (bool(flags&64)!=(pos==size)) return bad;
        int status=decode(msg,r);
        if (status) return status;
        if (count++==index) selected=r;
    }
    if (!count) return bad;
    if (index>=count) return RFID_INVALID;
    selected.count=count;
    *out=selected;
    return RFID_OK;
}

int32_t rfid_ndef_read_v1(rfid_handle h, uint8_t *dst, uint32_t capacity, uint16_t *length) {
    if (!h || !dst || !length) return RFID_INVALID;
    *length=0;
    uint8_t cc[4];
    int status=rfid_type2_read(h,3,1,0,cc,4);
    if (status) return status;
    if (cc[0]!=0xe1) return RFID_NDEF_ABSENT;
    if ((cc[1]>>4)!=1 || (cc[3]&0xf0)) return unsupported;
    unsigned limit=cc[2]*8u;
    if (!limit || limit>RFID_NDEF_MAX) return bad;
    uint8_t buf[RFID_NDEF_MAX];
    unsigned pos=0, loaded=0;
    // Fetch only windows needed to locate and read the first NDEF TLV.
    auto ensure=[&](unsigned need)->int {
        if (need>limit) return bad;
        while (loaded<need) {
            unsigned pages=(limit-loaded>=16) ? 4 : (limit-loaded)/4;
            int rc=rfid_type2_read(h,4+loaded/4,pages,0,buf+loaded,sizeof buf-loaded);
            if (rc) return rc;
            loaded+=4*pages;
        }
        return 0;
    };
    while (pos<limit) {
        if ((status=ensure(pos+1))) return status;
        unsigned tag=buf[pos++];
        if (!tag) continue;
        if (tag==0xfe) break;
        // Reserved memory and dynamic lock ranges need a non-contiguous mapping.
        if (tag==1 && pos==1 && limit==144 && !std::memcmp(buf,lock213,5)) {
            pos=5;
            continue;
        }
        if (tag!=3 && tag!=0xfd) return unsupported;
        if ((status=ensure(pos+1))) return status;
        unsigned n=buf[pos++];
        if (n==255) {
            if ((status=ensure(pos+2))) return status;
            n=(buf[pos]<<8)|buf[pos+1];
            pos+=2;
            if (n<255 || n==65535) return bad;
        }
        if (n>limit-pos) return bad;
        if (tag==3) {
            if (!n) return RFID_NDEF_ABSENT;
            if (capacity<n) return RFID_INVALID;
            if ((status=ensure(pos+n))) return status;
            rfid_ndef_record_v1 first{};
            if ((status=rfid_ndef_decode_v1(buf+pos,n,0,&first))) return status;
            std::memcpy(dst,buf+pos,n);
            *length=n;
            return RFID_OK;
        }
        pos+=n;
    }
    return RFID_NDEF_ABSENT;
}

int32_t rfid_ndef_write_v1(rfid_handle h, const uint8_t *msg, uint32_t size) {
    if (!h || !msg || !size || size>RFID_NDEF_MAX) return RFID_INVALID;
    rfid_ndef_record_v1 first{};
    int rc=rfid_ndef_decode_v1(msg,size,0,&first);
    if (rc) return rc;

    uint8_t cc[4];
    rc=rfid_type2_read(h,3,1,0,cc,4);
    if (rc) return rc;
    if (cc[0]!=0xe1 || (cc[1]>>4)!=1) return unsupported;
    if (cc[3]) return RFID_DENIED;
    unsigned limit=8u*cc[2];
    if (!limit || limit>RFID_NDEF_MAX) return bad;
    unsigned header=size<255 ? 2 : 4;
    if (size+header>limit) return RFID_NDEF_SPACE;
    uint8_t old[RFID_NDEF_MAX], next[RFID_NDEF_MAX];
    rc=rfid_type2_read(h,4,limit/4,0,old,sizeof old);
    if (rc) return rc;
    unsigned base=limit==144 && !std::memcmp(old,lock213,5) ? 5 : 0;
    if (old[base]!=3) return unsupported;
    if (base+header+size>limit) return RFID_NDEF_SPACE;
    unsigned len=old[base+1], start=base+2;
    if (len==255) {
        len=(old[base+2]<<8)|old[base+3];
        if (len<255) return bad;
        start=base+4;
    }
    if (len>limit-start) return bad;
    if (len) {
        rc=rfid_ndef_decode_v1(old+start,len,0,&first);
        if (rc) return rc;
    }
    if (len==size && !std::memcmp(old+start,msg,size)) return RFID_OK;

    unsigned end=start+len;
    if (end<limit && old[end]==0xfe) ++end;
    else for (unsigned i=end;i<limit;i++) if (old[i]) return unsupported;
    unsigned used=base+header+size;
    unsigned extent=used+(used<limit);
    // Bytes after a terminator may belong to another application.
    for (unsigned i=end;i<extent;i++) if (old[i]) return RFID_NDEF_SPACE;
    std::memcpy(next,old,limit);
    std::memset(next+base,0,end-base);
    next[base]=3;
    next[base+1]=header==2 ? uint8_t(size) : 255;
    if (header==4) {
        next[base+2]=uint8_t(size>>8);
        next[base+3]=uint8_t(size);
    }
    std::memcpy(next+base+header,msg,size);
    if (used<limit) next[used]=0xfe;

    auto write_checked=[&](unsigned offset, const uint8_t *page)->int {
        auto number=uint8_t(4+offset/4);
        int status=rfid_type2_write(h,number,page);
        if (status) return status;
        uint8_t actual[4];
        status=rfid_type2_read(h,number,1,0,actual,4);
        if (status) return status;
        return std::memcmp(page,actual,4) ? int(RFID_NDEF_VERIFY) : 0;
    };
    // Publish the length last. A failed transfer can leave an empty TLV.
    uint8_t empty[]={3,0,0xfe,0};
    const unsigned commit=base&~3u;
    if (base) {
        empty[0]=old[commit]; empty[1]=3; empty[2]=0; empty[3]=0xfe;
    }
    if (len && (rc=write_checked(commit,empty))) return rc;
    for (unsigned i=commit+4;i<limit;i+=4) {
        if (std::memcmp(old+i,next+i,4) && (rc=write_checked(i,next+i))) return rc;
    }
    if ((rc=write_checked(commit,next+commit))) return rc;
    rc=rfid_type2_read(h,4,limit/4,0,old,sizeof old);
    if (rc) return rc;
    return std::memcmp(old,next,limit) ? int(RFID_NDEF_VERIFY) : 0;
}

static int single_record(rfid_handle h, uint8_t type, const char *lang,
                         const uint8_t *data, uint32_t size) {
    if (!h || !data || !lang || size>RFID_NDEF_MAX) return RFID_INVALID;
    size_t language=std::strlen(lang);
    if (language>63 || (type=='T' && !language)) return RFID_INVALID;
    unsigned payload=1+unsigned(language)+size;
    bool short_record=payload<256;
    unsigned pos=short_record ? 3 : 6;
    if (pos+1+payload>RFID_NDEF_MAX) return RFID_NDEF_SPACE;
    uint8_t msg[RFID_NDEF_MAX]={};
    msg[0]=short_record ? 0xd1 : 0xc1;
    msg[1]=1;
    if (!short_record) msg[4]=uint8_t(payload>>8);
    msg[pos-1]=uint8_t(payload);
    msg[pos++]=type;
    // URI identifier zero keeps the full supplied UTF-8 URI.
    msg[pos++]=uint8_t(language);
    std::memcpy(msg+pos,lang,language);
    pos+=unsigned(language);
    std::memcpy(msg+pos,data,size);
    return rfid_ndef_write_v1(h,msg,pos+size);
}

int32_t rfid_ndef_write_text_v1(rfid_handle h, const char *language,
                                const uint8_t *text, uint32_t size) {
    return single_record(h,'T',language,text,size);
}

int32_t rfid_ndef_write_uri_v1(rfid_handle h, const char *uri) {
    if (!uri || !*uri || std::strlen(uri)>RFID_NDEF_MAX) return RFID_INVALID;
    return single_record(h,'U',"",reinterpret_cast<const uint8_t*>(uri),uint32_t(std::strlen(uri)));
}
