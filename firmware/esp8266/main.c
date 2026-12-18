#include "user_config.h"
#include "ets_sys.h"
#include "osapi.h"
#include "user_interface.h"
#include "driver/uart_register.h"
#include "wire.h"

#include "layout.h"
#include "spi_flash.h"
#include "drivers/mfrc522.h"
#include "platform.h"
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
    reader_step(&reader,ms,&tx);
    for (unsigned i=0; i<64 && !tx.size && !reader.phase; ++i) {
        if (!(READ_PERI_REG(UART_STATUS(0)) & UART_RXFIFO_CNT)) break;
        feed(&rx, (uint8_t)READ_PERI_REG(UART_FIFO(0)), ms, dispatch, &tx);
    }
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
    esp_reader_init(&reader.bus);
    tx.reader=&reader;
    os_timer_disarm(&timer);
    os_timer_setfn(&timer,tick,0);
    os_timer_arm(&timer,2,1);
}
