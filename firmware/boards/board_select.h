#pragma once
#include <board.h>
#define PIN_UNUSED (-1)
#define BSP_STRING_(x) #x
#define BSP_STRING(x) BSP_STRING_(x)
#include BSP_STRING(configurations/BSP_CONFIG.h)

#if BOARD_FLASH_MB != 4
#error "Only the 4 MB map 4 layout is supported"
#endif
#define SPI_FLASH_SIZE_MAP 4
#define RFID_USE_IRQ (RFID_PIN_IRQ != PIN_UNUSED)
#define RFID_USE_RESET (RFID_PIN_RST != PIN_UNUSED)

#if RFID_PIN_SCK != 14 || RFID_PIN_MISO != 12 || RFID_PIN_MOSI != 13
#error "Invalid ESP8266 HSPI pins"
#endif
#if RFID_PIN_IRQ == 16
#error "GPIO16 cannot receive GPIO interrupts"
#endif
// Reject UART0, flash, boot straps and HSPI even for custom boards.
#define BSP_FREE(p) (((p)==4 || (p)==5 || (p)==16) && BOARD_AVAILABLE(p))
#define BSP_OPTIONAL(p) ((p)==PIN_UNUSED || BSP_FREE(p))
#if !BSP_FREE(RFID_PIN_CS) || !BSP_OPTIONAL(RFID_PIN_IRQ) || !BSP_OPTIONAL(RFID_PIN_RST) || !BSP_OPTIONAL(BUZZER_PIN) || !BSP_OPTIONAL(BUTTON_PIN)
#error "Missing CS or reserved GPIO"
#endif
#if !BSP_OPTIONAL(STATUS_LED_PIN) && !(STATUS_LED_PIN == BOARD_LED_PIN && STATUS_LED_PIN == 2 && BOARD_LED_ACTIVE_LOW)
#error "Unsafe LED assignment"
#endif

// C99 constant expressions also reject missing definitions and duplicate pins.
#define BSP_BIT(p) ((p)==PIN_UNUSED ? 0u : (1u << ((p)&31)))
#define BSP_MASK(op) (BSP_BIT(RFID_PIN_CS) op BSP_BIT(RFID_PIN_RST) op BSP_BIT(RFID_PIN_IRQ) op BSP_BIT(STATUS_LED_PIN) op BSP_BIT(BUZZER_PIN) op BSP_BIT(BUTTON_PIN))
typedef char bsp_pin_conflict[BSP_MASK(+) == BSP_MASK(|) ? 1 : -1];
typedef char bsp_board_valid[sizeof(BOARD_NAME)<=16 && BOARD_ID>0 && BOARD_ID<=65535 ? 1 : -1];
