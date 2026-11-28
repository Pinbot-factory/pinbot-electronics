// Read-only USB console for the Pinbot CM5 supervisor RP2354B.
// USB is enabled only while `HOST_ALIVE` (GPIO4) is high; when it drops the chip
// reboots via the watchdog and waits for CM5 again with USB off.
// On command prints supervisor inputs, an I2C_SYS scan, ADS1015 telemetry and STUSB4500 state:
// `s` or Enter = status, `h` = help.
// Nothing is driven except D12: rails, `PWR_KILL`, `nHUB_RESET` stay at reset defaults.

#include <stdio.h>
#include "pico/stdlib.h"
#include "pico/stdio_usb.h"
#include "hardware/i2c.h"
#include "hardware/watchdog.h"

#define PIN_SDA 0
#define PIN_SCL 1
#define PIN_HEARTBEAT 2
#define PIN_HOST_ALIVE 4
#define PIN_USB_J_B_FAULT 6
#define PIN_DUT_FAULT 10
#define PIN_LED 11
#define PIN_PG_TPS 13

#define I2C_SYS i2c0
#define I2C_TIMEOUT_US 2000
#define ADDR_STUSB4500 0x28
#define ADDR_ADS1015 0x48

#define WATCHDOG_MS 2000
#define BLINK_MS 250

// IMON: R19 = 1k1, G_IMON = 243uA/A (TPS25983 datasheet, eq. 8)
#define IMON_V_PER_A (1100.0f * 243e-6f)

static volatile uint32_t heartbeat_edges;

static void heartbeat_isr(uint gpio, uint32_t events) {
    (void)gpio;
    (void)events;
    heartbeat_edges++;
}

static void input_init(uint pin) {
    gpio_init(pin);
    gpio_disable_pulls(pin);  // all inputs have external pull-ups or dividers
}

static bool host_alive(void) {
    return gpio_get(PIN_HOST_ALIVE);
}

static void wait_for_host(void) {
    gpio_put(PIN_LED, 1);  // steady D12 = waiting for CM5, USB off
    while (!host_alive()) {
        watchdog_update();
        sleep_ms(20);
    }
}

static void check_host(void) {
    // Three low samples in a row: CM5 is gone, reboot to drop USB.
    for (int i = 0; i < 3; i++) {
        if (host_alive()) {
            return;
        }
        sleep_ms(5);
    }
    watchdog_reboot(0, 0, 1);
    while (true) {
    }
}

static bool reg_read(uint8_t addr, uint8_t reg, uint8_t *buf, size_t len) {
    if (i2c_write_timeout_us(I2C_SYS, addr, &reg, 1, true, I2C_TIMEOUT_US) != 1) {
        return false;
    }
    return i2c_read_timeout_us(I2C_SYS, addr, buf, len, false, I2C_TIMEOUT_US) == (int)len;
}

static void i2c_scan(void) {
    printf("i2c0:");
    for (uint8_t addr = 0x08; addr < 0x78; addr++) {
        uint8_t b;
        if (i2c_read_timeout_us(I2C_SYS, addr, &b, 1, false, I2C_TIMEOUT_US) == 1) {
            printf(" 0x%02x", addr);
        }
    }
    printf("\n");
}

// Single-shot, PGA +-4.096V (2mV/LSB), 1600SPS, comparator off.
static bool ads_read_mv(uint ch, int *mv) {
    uint16_t cfg = 0x8000 | ((0x4 + ch) << 12) | (1 << 9) | (1 << 8) | (4 << 5) | 0x3;
    uint8_t wr[3] = {0x01, cfg >> 8, cfg & 0xff};
    if (i2c_write_timeout_us(I2C_SYS, ADDR_ADS1015, wr, 3, false, I2C_TIMEOUT_US) != 3) {
        return false;
    }
    uint8_t b[2];
    for (int i = 0; i < 10; i++) {
        sleep_ms(1);
        if (!reg_read(ADDR_ADS1015, 0x01, b, 2)) {
            return false;
        }
        if (b[0] & 0x80) {
            if (!reg_read(ADDR_ADS1015, 0x00, b, 2)) {
                return false;
            }
            int16_t raw = (int16_t)((b[0] << 8) | b[1]) >> 4;
            *mv = raw * 2;
            return true;
        }
    }
    return false;
}

static void ads_report(void) {
    static const char *name[4] = {"IMON", "VIN", "5V", "3V3_SW"};
    static const float scale[4] = {1.0f, 12.0f, 2.0f, 2.0f};  // R89/R90, R84/R85, R82/R83
    printf("ads1015:");
    for (uint ch = 0; ch < 4; ch++) {
        int mv;
        if (!ads_read_mv(ch, &mv)) {
            printf(" %s ERR", name[ch]);
            continue;
        }
        float v = mv / 1000.0f * scale[ch];
        if (ch == 0) {
            printf(" IMON %.3fV (%.2fA)", v, v / IMON_V_PER_A);
        } else {
            printf(" %s %.2fV", name[ch], v);
        }
    }
    printf("\n");
}

static uint32_t le32(const uint8_t *b) {
    return b[0] | (b[1] << 8) | (b[2] << 16) | ((uint32_t)b[3] << 24);
}

// Register addresses follow ST's public STUSB4500 driver; reads only, NVM untouched.
static void stusb_report(void) {
    uint8_t id, numb, b[4];
    if (!reg_read(ADDR_STUSB4500, 0x2f, &id, 1) || !reg_read(ADDR_STUSB4500, 0x70, &numb, 1)) {
        printf("stusb4500: ERR\n");
        return;
    }
    printf("stusb4500: id 0x%02x", id);
    numb &= 0x07;
    for (uint i = 0; i < numb && i < 3; i++) {
        if (reg_read(ADDR_STUSB4500, 0x85 + 4 * i, b, 4)) {
            uint32_t pdo = le32(b);
            printf(" | SNK_PDO%u %.2fV %.2fA", i + 1,
                   ((pdo >> 10) & 0x3ff) * 0.05f, (pdo & 0x3ff) * 0.01f);
        }
    }
    if (reg_read(ADDR_STUSB4500, 0x91, b, 4)) {
        uint32_t rdo = le32(b);
        printf(" | RDO pos %lu op %.2fA max %.2fA", (unsigned long)((rdo >> 28) & 0x7),
               ((rdo >> 10) & 0x3ff) * 0.01f, (rdo & 0x3ff) * 0.01f);
    }
    printf("\n");
}

static void help(void) {
    printf("\npinbot console: s or Enter = status, h = help\n");
}

static void report(void) {
    uint32_t edges = heartbeat_edges;
    heartbeat_edges = 0;
    printf("\n--- pinbot console, uptime %lus ---\n", (unsigned long)(to_ms_since_boot(get_absolute_time()) / 1000));
    printf("inputs: HOST_ALIVE=%d PG_TPS=%d nDUT_FAULT=%d nUSB_J_B_FAULT=%d nHEARTBEAT=%d edges=%lu (since last s)\n",
           gpio_get(PIN_HOST_ALIVE), gpio_get(PIN_PG_TPS), gpio_get(PIN_DUT_FAULT),
           gpio_get(PIN_USB_J_B_FAULT), gpio_get(PIN_HEARTBEAT), (unsigned long)edges);
    i2c_scan();
    ads_report();
    stusb_report();
}

int main(void) {
    watchdog_enable(WATCHDOG_MS, true);

    gpio_init(PIN_LED);
    gpio_set_dir(PIN_LED, GPIO_OUT);
    input_init(PIN_HOST_ALIVE);
    input_init(PIN_PG_TPS);
    input_init(PIN_DUT_FAULT);
    input_init(PIN_USB_J_B_FAULT);
    input_init(PIN_HEARTBEAT);
    gpio_set_irq_enabled_with_callback(PIN_HEARTBEAT, GPIO_IRQ_EDGE_RISE | GPIO_IRQ_EDGE_FALL,
                                       true, heartbeat_isr);

    // I2C_SYS pull-ups R115/R116 are on the always-on rail.
    i2c_init(I2C_SYS, 100 * 1000);
    gpio_set_function(PIN_SDA, GPIO_FUNC_I2C);
    gpio_set_function(PIN_SCL, GPIO_FUNC_I2C);
    gpio_disable_pulls(PIN_SDA);
    gpio_disable_pulls(PIN_SCL);

    wait_for_host();
    stdio_usb_init();

    absolute_time_t next_blink = make_timeout_time_ms(BLINK_MS);
    bool was_connected = false;
    while (true) {
        check_host();
        watchdog_update();
        if (time_reached(next_blink)) {
            gpio_xor_mask(1u << PIN_LED);
            next_blink = make_timeout_time_ms(BLINK_MS);
        }
        bool connected = stdio_usb_connected();
        if (connected && !was_connected) {
            help();
        }
        was_connected = connected;

        int c = getchar_timeout_us(10 * 1000);
        if (c == 's' || c == '\r') {
            report();
        } else if (c == 'h' || c == '?') {
            help();
        } else if (c != PICO_ERROR_TIMEOUT && c != '\n') {
            printf("unknown command, h for help\n");
        }
    }
}
