#include "wire.h"

uint16_t get16(const uint8_t *p) {
    return p[0] | ((uint16_t)p[1] << 8);
}

static void put16(uint8_t *p, uint16_t value) {
    p[0] = (uint8_t)value;
    p[1] = (uint8_t)(value >> 8);
}

static uint16_t crc(const uint8_t *p, unsigned n) {
    uint16_t value = 0xffff;
    while (n--) {
        value ^= (uint16_t)*p++ << 8;
        for (int i = 0; i < 8; ++i)
            value = (uint16_t)((value << 1) ^ ((value & 0x8000) ? 0x1021 : 0));
    }
    return value;
}

unsigned encode(uint8_t *out, uint8_t flags, uint16_t seq, uint16_t cmd,
                const uint8_t *data, unsigned size) {
    if (size > MAX_DATA || (size && !data)) return 0;
    put16(out, 0xaa55);
    out[2] = 1;
    out[3] = flags;
    put16(out + 4, seq);
    put16(out + 6, cmd);
    put16(out + 8, (uint16_t)size);
    for (unsigned i = 0; i < size; ++i) out[10+i] = data[i];
    put16(out + 10 + size, crc(out + 2, 8 + size));
    return 12 + size;
}

void feed(parser *p, uint8_t byte, uint32_t ms, receiver receive, void *ctx) {
    if (ms - p->last_ms >= 100u) p->used = 0;
    p->last_ms = ms;
    uint8_t *b = p->bytes;
    b[p->used++] = byte;
    unsigned start = 0;
    while (start < p->used) {
        const uint8_t *f = b + start;
        unsigned n = p->used - start;
        if (f[0] != 0x55 || (n >= 2 && f[1] != 0xaa) ||
            (n >= 3 && f[2] != 1) || (n >= 4 && (f[3] & 0xf0))) {
            ++start;
            continue;
        }
        if (n < 10) break;
        unsigned size = get16(f + 8) + 12u;
        if (size <= FRAME_SIZE) {
            if (n < size) break;
            if (crc(f + 2, size - 4) == get16(f + size - 2)) {
                receive(ctx, f);
                start += size;
                continue;
            }
        }
        ++start;
    }
    // Preserve a partial sync word or an embedded frame after corruption.
    if (start) {
        p->used -= start;
        for (unsigned i = 0; i < p->used; ++i) b[i] = b[start+i];
        // Do not retain processed authentication frames in the UART parser.
        for (unsigned i=0;i<start;i++) b[p->used+i]=0;
    }
}
