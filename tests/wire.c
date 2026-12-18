#include "wire.h"
#include <string.h>
#define CHECK(x) do { if (!(x)) return __LINE__; } while (0)
static int count;
static void received(void *ctx, const uint8_t *frame) {
    ++count;
    dispatch(ctx, frame);
}

int main(void) {
    // Independent CRC from binascii.crc_hqx(header, 0xffff).
    const uint8_t ping[] = {0x55,0xaa,1,0,1,0,1,0,0,0,0xf9,0x45};
    uint8_t frame[FRAME_SIZE], data[MAX_DATA] = {0};
    parser p = {0};
    reply out = {0};
    CHECK(encode(frame,0,1,PING,0,0) == sizeof ping);
    CHECK(!memcmp(ping,frame,sizeof ping));
    frame[10] ^= 1;
    feed(&p,0x55,0,received,&out);
    for (unsigned i=0;i<12;i++) feed(&p,frame[i],0,received,&out);
    CHECK(count == 0);
    for (unsigned i=0;i<24;i++) feed(&p,ping[i%12],1,received,&out);
    CHECK(count == 2 && out.size == 12 && out.bytes[3] == RESPONSE);
    CHECK(!encode(frame,0,1,PING,data,513));
    CHECK(encode(frame,0,1,PING,data,512) == FRAME_SIZE);
    for (unsigned i=0;i<10;i++) feed(&p,frame[i],2,received,&out);
    for (unsigned i=0;i<12;i++) feed(&p,ping[i],102,received,&out);
    CHECK(count == 3);
    for (unsigned i=0;i<FRAME_SIZE;i++) feed(&p,frame[i],103,received,&out);
    CHECK(count == 4 && out.bytes[3] == ERROR_RESPONSE && out.bytes[10] == 2);
    return 0;
}
