// Writes require a completed full read, a sector address and a matching CRC.
#include <stdint.h>
extern int SPIRead(uint32_t, void *, uint32_t);
extern int SPIEraseSector(uint32_t);
extern int SPIWrite(uint32_t, const void *, uint32_t);
extern void spi_flash_attach(void);
extern uint32_t flashchip[];
#define REG(addr) (*(volatile uint32_t *)(addr))
#define UART REG(0x60000000)
#define STATUS REG(0x6000001c)
#define DIV REG(0x60000014)
#define SPI_CMD REG(0x60000200)
#define SPI_DATA REG(0x60000240)

static void send32(uint32_t v) {
    for (unsigned i=0;i<4;i++,v>>=8) {
        while (((STATUS>>16)&255)>=120) {}
        UART=v&255;
    }
}

static unsigned receive(void) {
    while (!(STATUS&255)) {}
    return UART&255;
}

static uint32_t get32(void) {
    uint32_t v=0;
    for (unsigned i=0;i<32;i+=8) v|=receive()<<i;
    return v;
}

static uint32_t update(uint32_t crc,uint32_t word) {
    crc^=word;
    for (unsigned b=0;b<32;b++)
        crc=(crc>>1)^((0u-(crc&1))&0xedb88320u);
    return crc;
}

static int readback(uint32_t addr,uint32_t *buffer) {
    if (SPIRead(addr,buffer,4096)) return 0;
    send32(addr);
    uint32_t crc=~0u;
    for (unsigned i=0;i<1024;i++) {
        send32(buffer[i]);
        crc=update(crc,buffer[i]);
    }
    send32(~crc);
    return 1;
}

void start(void) {
    // Poll UART directly, keeping ROM interrupt handlers from consuming requests.
    __asm__ volatile ("rsil a2, 15" ::: "a2","memory");
    spi_flash_attach();
    SPI_DATA=0;
    SPI_CMD=1u<<28; // RDID
    while (SPI_CMD) {}
    uint32_t id=SPI_DATA&0xffffff;
    while (receive()!='I') {}
    send32(0x32435245);
    send32(id);
    if (receive()!='R') return;
    unsigned exponent=id>>16;
    if (exponent<19 || exponent>24) return;
    uint32_t size=1u<<exponent;
    flashchip[1]=size; // ROM RAM descriptor, chip_size
    DIV=(DIV+2)/4;
    uint32_t *buffer=(uint32_t *)0x3ffe9000;
    for (uint32_t addr=0;addr<size;addr+=4096) {
        if (receive()!='N') return;
        if (!readback(addr,buffer)) return;
    }
    while (size==0x400000 && get32()==0x33524357) {
        uint32_t addr=get32();
        if (addr>=size || (addr&4095)) return;
        uint32_t crc=update(~0u,addr);
        for (unsigned i=0;i<1024;i++) {
            buffer[i]=get32();
            crc=update(crc,buffer[i]);
        }
        if (~crc!=get32()) return;
        if (SPIEraseSector(addr>>12)) return;
        for (unsigned i=0;i<4096;i+=256)
            if (SPIWrite(addr+i,buffer+i/4,256)) return;
        if (!readback(addr,buffer)) return;
    }
}
