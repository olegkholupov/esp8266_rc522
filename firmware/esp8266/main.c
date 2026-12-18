#include "user_config.h"
#include "ets_sys.h"
#include "osapi.h"
#include "user_interface.h"
#include "driver/uart_register.h"
#include "wire.h"

#include "src/npart.h"
#include "layout.h"
#include "spi_flash.h"
#include "drivers/mfrc522.h"
#include "platform.h"
#include "src/indicator.h"
static np_store store;
static int flash_read(void *ctx,unsigned addr,void *buf,unsigned len) {
    return addr+len<=0x3000 && spi_flash_read(NP_BASE+addr,buf,len)==SPI_FLASH_RESULT_OK;
}
static int flash_erase(void *ctx,unsigned slot) {
    return slot<3 && spi_flash_erase_sector(NP_BASE/4096+slot)==SPI_FLASH_RESULT_OK;
}
static int flash_write(void *ctx,unsigned addr,void *buf,unsigned len) {
    return addr+len<=0x3000 && spi_flash_write(NP_BASE+addr,buf,len)==SPI_FLASH_RESULT_OK;
}
static mfrc522 reader;
static parser rx;
static reply tx;
static os_timer_t timer;
static os_event_t queue[1];
static int registered;

void user_pre_init(void) {
    registered = system_partition_table_regist(partitions,
        sizeof partitions / sizeof partitions[0], SPI_FLASH_SIZE_MAP);
}

static void pump(os_event_t *event) {
    (void)event;
    static unsigned sent;
    static uint32_t previous, ms, remainder;
    uint32_t now = system_get_time();
    uint32_t delta = now - previous + remainder;
    previous = now;
    ms += delta / 1000;
    remainder = delta % 1000;
    tx.now=ms;
    if (store.restart && !tx.size) {
        // NONOS schedules the restart. Reissuing it every tick postpones it.
        if (store.restart==1 && !(READ_PERI_REG(UART_STATUS(0)) & (UART_TXFIFO_CNT<<UART_TXFIFO_CNT_S))) {
            store.restart=2;
            os_timer_disarm(&timer);
            system_restart();
        }
        return;
    }
    reader_step(&reader,ms,&tx);
    watch_tick(&tx,0);
    for (unsigned i=0; i<64 && !tx.size && !reader.phase; ++i) {
        if (!(READ_PERI_REG(UART_STATUS(0)) & UART_RXFIFO_CNT)) break;
        feed(&rx, (uint8_t)READ_PERI_REG(UART_FIFO(0)), ms, dispatch, &tx);
    }
    if ((!rx.used || ms-rx.last_ms>=100) && !tx.size) watch_tick(&tx,1);
    if (!sent && tx.size) led_response(&store,&tx);
    store.led_on=esp_indicator(led_tick(&store,&reader,ms));
    while (sent < tx.size &&
           ((READ_PERI_REG(UART_STATUS(0)) >> UART_TXFIFO_CNT_S) & UART_TXFIFO_CNT) < 126)
        WRITE_PERI_REG(UART_FIFO(0), tx.bytes[sent++]);
    if (sent == tx.size) sent = tx.size = 0;
}

static void tick(void *arg) {
    (void)arg;
    // A full queue means a pump is already pending.
    system_os_post(0,0,0);
}

void user_init(void) {
    system_set_os_print(0);
    if (!registered) return;
    tx.chip_id = system_get_chip_id();
    tx.flash_id = spi_flash_get_id();
    wifi_set_opmode_current(NULL_MODE);
    WRITE_PERI_REG(UART_CLKDIV(0), 80000000u / 115200u);
    if (!system_os_task(pump,0,queue,1)) return;
    partition_item_t part;
    if ((tx.flash_id>>16 & 255)!=0x16 ||
        !system_partition_get_item(SYSTEM_PARTITION_CUSTOMER_BEGIN+1,&part) ||
        part.addr!=NP_BASE || part.size!=0x3000) return;
    np_init(&store,(np_io){0,flash_read,flash_erase,flash_write});
    tx.config=&store;
    system_update_cpu_freq(store.boot.cpu_mhz);
    reader.gain=store.current.gain;
    reader.timeout_ms=store.current.timeout_ms;
    esp_reader_init(&reader.bus,&store.boot);
    tx.reader=&reader;
    os_timer_disarm(&timer);
    os_timer_setfn(&timer,tick,0);
    os_timer_arm(&timer,2,1);
}
