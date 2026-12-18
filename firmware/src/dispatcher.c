#include "wire.h"
#include "npart.h"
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

    if (cmd>=CFG_GET && cmd<=FACTORY_PROVISION) return np_dispatch(out,frame);
    uint8_t data[18] = {0};
    unsigned size = 0;
    uint8_t flags = RESPONSE;
    switch (cmd) {
    case T2_INFO: case T2_READ: case T2_WRITE: case T2_FAST:
    case T2_AUTH: case T2_COUNTER: case T2_SIGNATURE: case T2_INIT_CC: {
        static const uint8_t lengths[]={1,1,5,2,4,1,0,1};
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
    case CLASSIC_AUTH:
    case CLASSIC_WRITE:
    case CLASSIC_READ:
        if (get16(frame+8)!=(cmd==CLASSIC_AUTH ? 8 : cmd==CLASSIC_WRITE ? 17 :
                             (cmd==CLASSIC_INCREMENT || cmd==CLASSIC_DECREMENT) ? 5 : 1)) break;
        if (out->reader) {
            classic_start(out->reader,seq,cmd,frame+10,out->now,out);
            return;
        }
        flags=ERROR_RESPONSE;
        data[0]=data[1]=1;
        size=2;
        break;
    case READER_VERSION:
    case READER_RESET:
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
        data[3] = 7;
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
