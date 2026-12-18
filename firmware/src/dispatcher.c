#include "wire.h"
#include "npart.h"
#include "lab.h"
#include "drivers/mfrc522.h"
#include "boards/board_select.h"

static void put32(uint8_t *p, uint32_t v) {
    for (unsigned i=0; i<4; ++i) p[i] = (uint8_t)(v >> (8*i));
}

void dispatch(void *ctx, const uint8_t *frame) {
    reply *out = ctx;
    uint16_t seq = get16(frame + 4);
    uint16_t cmd = get16(frame + 6);
    if (!seq || frame[3]) return;
    if (out->config && ((cmd>=READER_RESET && cmd<CFG_GET) || cmd==LAB_BEGIN))
        ((np_store *)out->config)->watch.enabled=0;

#if RFID_ENABLE_ENGINEERING
    if (out->reader && lab_dispatch(out,frame)) return;
#endif
    if (cmd>=WATCH_BEGIN && cmd<=WATCH_MULTI) return watch_dispatch(out,frame);
    if (cmd>=CFG_GET && cmd<=CFG_APPLY_ALL) return np_dispatch(out,frame);
    uint8_t data[18] = {0};
    unsigned size = 0;
    uint8_t flags = RESPONSE;
    switch (cmd) {
    case T2_INFO: case T2_READ: case T2_WRITE: case T2_FAST:
    case T2_AUTH: case T2_COUNTER: case T2_SIGNATURE: case T2_INIT_CC:
    case T2_SECURITY: case T2_TEARING: case T2_INCREMENT: case T2_PASSWORD:
    case T2_PACK: case T2_POLICY: case T2_LOCK: {
        static const uint8_t lengths[]={1,1,5,2,4,1,0,1,0,1,4,4,2,3,2};
        if (get16(frame+8)!=lengths[cmd-T2_INFO]) break;
        if (out->reader) {
            type2_start(out->reader,seq,cmd,frame+10,out->now,out);
            return;
        }
        flags=ERROR_RESPONSE;
        data[0]=data[1]=1;
        size=2;
        break;
    }
    case CLASSIC_INCREMENT:
    case CLASSIC_DECREMENT:
    case CLASSIC_RESTORE:
    case CLASSIC_TRANSFER:
    case CLASSIC_ACCESS:
    case CLASSIC_REKEY:
    case CLASSIC_AUTH:
    case CLASSIC_WRITE:
    case CLASSIC_READ:
        if (get16(frame+8)!=(cmd==CLASSIC_AUTH ? 8 : (cmd==CLASSIC_WRITE || cmd==CLASSIC_REKEY) ? 17 :
                             (cmd==CLASSIC_INCREMENT || cmd==CLASSIC_DECREMENT) ? 5 : 1)) break;
        if (out->reader) {
            classic_start(out->reader,seq,cmd,frame+10,out->now,out);
            return;
        }
        flags=ERROR_RESPONSE;
        data[0]=data[1]=1;
        size=2;
        break;
    case CARD_SELECT: {
        unsigned n=get16(frame+8);
        if (!out->reader || (n!=4 && n!=7 && n!=10)) break;
        mfrc522 *r=out->reader;
        reader_start(r,seq,cmd,out->now);
        r->target[0]=n;
        for (unsigned i=0;i<n;++i) r->target[1+i]=frame[10+i];
        return;
    }
    case INVENTORY_TRACE:
        if (!out->reader || get16(frame+8)) break;
        out->size=encode(out->bytes,RESPONSE,seq,cmd,((mfrc522*)out->reader)->inv_trace,116);
        return;
    case CARD_LIST:
    case READER_VERSION:
    case READER_RESET:
    case ISO_SESSION:
    case CARD_IDENTIFY:
    case CARD_SCAN:
        if (get16(frame+8)) break;
        if (out->reader) {
            reader_start(out->reader,seq,cmd,out->now);
            return;
        }
        flags=ERROR_RESPONSE;
        data[0]=data[1]=1;
        size=2;
        break;
    case PING: break;
    case DEVICE_INFO:
        data[0] = 1;
        data[1] = out->simulated;
        data[3] = 16;
        size = 5;
        break;
    case BOARD_INFO: {
        static const char name[] = BOARD_NAME;
        data[0] = BOARD_ID & 255;
        data[1] = BOARD_ID >> 8;
        for (unsigned i=0; i<sizeof name; ++i) data[2+i] = name[i];
        size = 18;
        break;
    }
    case HARDWARE_CONFIG: {
        uint8_t pins[] = { RFID_PIN_CS, RFID_PIN_RST, RFID_PIN_IRQ,
            RFID_PIN_SCK, RFID_PIN_MISO, RFID_PIN_MOSI, STATUS_LED_PIN, BUZZER_PIN, BUTTON_PIN };
        if (out->config) {
            const rfid_config_v1 *v=&((np_store *)out->config)->boot;
            pins[0]=v->cs; pins[1]=v->reset; pins[2]=v->irq;
        }
        size = sizeof pins;
        for (unsigned i=0; i<size; ++i) data[i] = pins[i];
        break;
    }
    case CHIP_INFO:
        put32(data,out->chip_id);
        size = 4;
        break;
    case FLASH_INFO:
        put32(data,out->flash_id);
        data[4] = BOARD_FLASH_MB;
        data[5] = SPI_FLASH_SIZE_MAP;
        size = 6;
        break;
    default:
        flags = ERROR_RESPONSE;
        data[0] = 1;
        size = 2;
    }
    if (flags == RESPONSE && get16(frame+8)) {
        flags = ERROR_RESPONSE;
        data[0] = 2;
        data[1] = 0;
        size = 2;
    }
    out->size = encode(out->bytes,flags,seq,cmd,data,size);
}
