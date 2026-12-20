// Blinks D12 USR (GPIO11) on the Pinbot CM5 supervisor RP2354B.
// Safety: only GPIO11 is configured. GPIO12 `PWR_KILL`, GPIO3 `nHUB_RESET`,
// rail enables and USB stay at reset defaults (Hi-Z, pull-down, USB off).
// The watchdog resets the chip if the loop hangs.

#include "pico/stdlib.h"
#include "hardware/watchdog.h"

#define LED_PIN 11
#define BLINK_MS 250
#define WATCHDOG_MS 1000

int main(void) {
    watchdog_enable(WATCHDOG_MS, true);

    gpio_init(LED_PIN);
    gpio_set_dir(LED_PIN, GPIO_OUT);

    while (true) {
        gpio_xor_mask(1u << LED_PIN);
        sleep_ms(BLINK_MS);
        watchdog_update();
    }
}
