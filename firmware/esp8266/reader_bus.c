#include "user_config.h"
#include "ets_sys.h"
#include "osapi.h"
#include "user_interface.h"
#include "gpio.h"
#include "driver/spi_register.h"
#include "platform.h"
#include "boards/board_select.h"
static const rfid_config_v1 *cfg;

static void output(unsigned pin, int high) {
    if (pin==16) {
        WRITE_PERI_REG(RTC_GPIO_OUT,(READ_PERI_REG(RTC_GPIO_OUT)&~1u) | !!high);
        SET_PERI_REG_MASK(RTC_GPIO_ENABLE,1);
    } else {
        unsigned mask=1u<<pin;
        gpio_output_set(high ? mask : 0,high ? 0 : mask,mask,0);
    }
}

static void configure(unsigned pin) {
    if (pin==16) {
        WRITE_PERI_REG(PAD_XPD_DCDC_CONF,(READ_PERI_REG(PAD_XPD_DCDC_CONF)&0xffffffbc)|1);
        CLEAR_PERI_REG_MASK(RTC_GPIO_CONF,1);
    } else if (pin==2) {
        PIN_FUNC_SELECT(PERIPHS_IO_MUX_GPIO2_U,FUNC_GPIO2);
    } else if (pin==4) {
        PIN_FUNC_SELECT(PERIPHS_IO_MUX_GPIO4_U,FUNC_GPIO4);
    } else {
        PIN_FUNC_SELECT(PERIPHS_IO_MUX_GPIO5_U,FUNC_GPIO5);
    }
}

int esp_indicator(int on) {
#if STATUS_LED_PIN != PIN_UNUSED
    static int previous=-1;
    if (previous!=on) {
        output(STATUS_LED_PIN,on!=BOARD_LED_ACTIVE_LOW);
        if (previous<0) configure(STATUS_LED_PIN);
        previous=on;
    }
    return STATUS_LED_PIN==16 ? on :
        (!!(gpio_input_get()&(1u<<STATUS_LED_PIN))!=BOARD_LED_ACTIVE_LOW);
#else
    return 0;
#endif
}

static void reset(void *ctx, int asserted) {
    (void)ctx;
    output(cfg->reset,!asserted);
}

static volatile int signalled;
static void irq_handler(void *ctx) {
    (void)ctx;
    GPIO_REG_WRITE(GPIO_STATUS_W1TC_ADDRESS,1u<<cfg->irq);
    signalled=1;
    system_os_post(0,0,0);
}

static int irq_active(void *ctx) {
    (void)ctx;
    return !(gpio_input_get() & (1u<<cfg->irq));
}

static int pending(void *ctx) {
    (void)ctx;
    int seen=signalled;
    signalled=0;
    return seen || !(gpio_input_get() & (1u<<cfg->irq));
}

static int exchange(void *ctx, uint8_t address, uint8_t value, uint8_t *input) {
    (void)ctx;
    if (READ_PERI_REG(SPI_CMD(1))&SPI_USR) return 0;
    WRITE_PERI_REG(SPI_W0(1),address|((uint32)value<<8));
    output(cfg->cs,0);
    WRITE_PERI_REG(SPI_CMD(1),SPI_USR);
    uint32 start=system_get_time();
    while (READ_PERI_REG(SPI_CMD(1))&SPI_USR) {
        if (system_get_time()-start>=100) {
            output(cfg->cs,1);
            return 0;
        }
    }
    *input=(uint8_t)(READ_PERI_REG(SPI_W0(1))>>8);
    output(cfg->cs,1);
    return 1;
}

static void speed(unsigned mhz) {
    // Restore the configured divider when the diagnostic batch ends.
    unsigned divider=40/(mhz ? mhz : cfg->spi_mhz);
    WRITE_PERI_REG(SPI_CLOCK(1),(1u<<18)|((divider-1)<<12)|((divider/2-1)<<6)|(divider-1));
}

void esp_reader_init(reader_bus *bus,const rfid_config_v1 *settings) {
    cfg=settings;
    configure(cfg->cs);
    output(cfg->cs,1);

    if (cfg->reset!=255) {
        configure(cfg->reset);
        output(cfg->reset,1);
        bus->reset=reset;
    }

    CLEAR_PERI_REG_MASK(PERIPHS_IO_MUX_CONF_U,SPI1_CLK_EQU_SYS_CLK);
    PIN_FUNC_SELECT(PERIPHS_IO_MUX_MTDI_U,2);
    PIN_FUNC_SELECT(PERIPHS_IO_MUX_MTCK_U,2);
    PIN_FUNC_SELECT(PERIPHS_IO_MUX_MTMS_U,2);
    // HSPI master, mode 0, 80 MHz / (2 * divider), low byte first, MSB first within bytes.
    WRITE_PERI_REG(SPI_CTRL(1),0);
    bus->micros=system_get_time;
    bus->speed=speed;
    speed(0);
    WRITE_PERI_REG(SPI_USER(1),SPI_USR_MOSI|SPI_CK_I_EDGE|1u);
    WRITE_PERI_REG(SPI_USER1(1),(15u<<17)|(15u<<8));
    bus->exchange=exchange;

    if (cfg->irq==255) return;
    configure(cfg->irq);
    // MFRC522 defaults to an open-drain IRQ. Keep the inactive input high.
    if (cfg->irq==4) PIN_PULLUP_EN(PERIPHS_IO_MUX_GPIO4_U);
    if (cfg->irq==5) PIN_PULLUP_EN(PERIPHS_IO_MUX_GPIO5_U);
    gpio_output_set(0,0,0,1u<<cfg->irq);
    ETS_GPIO_INTR_DISABLE();
    ETS_GPIO_INTR_ATTACH(irq_handler,0);
    GPIO_REG_WRITE(GPIO_STATUS_W1TC_ADDRESS,1u<<cfg->irq);
    gpio_pin_intr_state_set(cfg->irq,GPIO_PIN_INTR_NEGEDGE);
    ETS_GPIO_INTR_ENABLE();
    bus->interrupt=pending;
    bus->irq_active=irq_active;
}
