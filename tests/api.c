#include "rfid.h"
int main(void) {
    rfid_handle r = 0;
    rfid_info_v1 info;
    if (rfid_ping(0) != RFID_INVALID || rfid_open("sim://",&r)) return 1;
    for (int i=0;i<66000;i++)
        if (rfid_ping(r)) return 2;
    int bad = rfid_get_info_v1(r,&info) || info.protocol != 1 || !info.simulated;
#ifdef CHECK_D1
    rfid_board_v1 board;
    rfid_hardware_v1 hw;
    rfid_chip_v1 chip;
    rfid_flash_v1 flash;
    if (rfid_get_board_v1(r,&board) || board.id != 1 ||
        rfid_get_chip_v1(r,&chip) || chip.id ||
        rfid_get_flash_v1(r,&flash) || flash.megabytes != 4 || flash.map != 4 ||
        rfid_get_hardware_v1(r,&hw) || hw.cs != 4 || hw.sck != 14 ||
        hw.miso != 12 || hw.mosi != 13 || hw.led != 2) return 3;
#ifdef CHECK_default
    if (hw.irq != 5) return 4;
#else
    if (hw.irq != RFID_PIN_UNUSED) return 5;
#endif
#ifdef CHECK_minimal
    if (hw.reset != RFID_PIN_UNUSED) return 6;
#else
    if (hw.reset != 16) return 7;
#endif
#endif
    rfid_close(r);
    return bad;
}
