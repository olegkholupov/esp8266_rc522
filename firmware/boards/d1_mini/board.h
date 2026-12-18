#pragma once
#define BOARD_ID 1
#define BOARD_NAME "D1 Mini"
#define BOARD_FLASH_MB 4
#define BOARD_PIN_D0 16
#define BOARD_PIN_D1 5
#define BOARD_PIN_D2 4
#define BOARD_PIN_D3 0
#define BOARD_PIN_D4 2
#define BOARD_PIN_D5 14
#define BOARD_PIN_D6 12
#define BOARD_PIN_D7 13
#define BOARD_PIN_D8 15
#define BOARD_LED_PIN BOARD_PIN_D4
#define BOARD_LED_ACTIVE_LOW 1
#define BOARD_AVAILABLE(pin) ((pin) == 4 || (pin) == 5 || (pin) == 16)
