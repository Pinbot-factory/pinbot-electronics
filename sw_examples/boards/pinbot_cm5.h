// Board header for Pinbot CM5 rev 1.1 supervisor: RP2354B (QFN-80, 2MB in-package flash).
// Only definitions, the header is also included by the assembler.

// pico_cmake_set PICO_PLATFORM=rp2350

#ifndef _BOARDS_PINBOT_CM5_H
#define _BOARDS_PINBOT_CM5_H

#define PINBOT_CM5

// QFN-80 package: GPIO0-47
#define PICO_RP2350A 0

// D12 USR, active high through R36
#ifndef PICO_DEFAULT_LED_PIN
#define PICO_DEFAULT_LED_PIN 11
#endif

#define PICO_BOOT_STAGE2_CHOOSE_W25Q080 1

#ifndef PICO_FLASH_SPI_CLKDIV
#define PICO_FLASH_SPI_CLKDIV 2
#endif

// pico_cmake_set_default PICO_FLASH_SIZE_BYTES = (2 * 1024 * 1024)
#ifndef PICO_FLASH_SIZE_BYTES
#define PICO_FLASH_SIZE_BYTES (2 * 1024 * 1024)
#endif

#ifndef PICO_RP2350_A2_SUPPORTED
#define PICO_RP2350_A2_SUPPORTED 1
#endif

#endif
