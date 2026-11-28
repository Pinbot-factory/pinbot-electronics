// USB console for the Pinbot CM5 supervisor RP2354B.
// USB is enabled only while `HOST_ALIVE` (GPIO4) is high; when it drops the chip
// reboots via the watchdog and waits for CM5 again with USB off.
// Prints supervisor inputs, an I2C_SYS scan, ADS1015 telemetry and STUSB4500 state,
// and switches the J_B rails one by one on command (h = help). All rails start off.
// `i` shows chip stepping and flash ID, `f` erases and rewrites the last flash sector.
// `r` pulses `nHUB_RESET` low and releases it to Hi-Z. `PWR_KILL` is never touched.

#include <stdio.h>
#include "pico/stdlib.h"
#include "pico/stdio_usb.h"
#include "hardware/flash.h"
#include "hardware/i2c.h"
#include "hardware/structs/sysinfo.h"
#include "hardware/sync.h"
#include "hardware/watchdog.h"

#define PIN_SDA 0
#define PIN_SCL 1
#define PIN_HEARTBEAT 2
#define PIN_HUB_RESET 3
#define PIN_HOST_ALIVE 4
#define PIN_USB_J_B_EN 5
#define PIN_USB_J_B_FAULT 6
#define PIN_VIN_EN 7
#define PIN_5V_EN 8
#define PIN_3V3_EN 9
#define PIN_DUT_FAULT 10
#define PIN_LED 11
#define PIN_PG_TPS 13
#define PIN_E9_TEST 14  // U19 pad 13, not connected on the board

#define I2C_SYS i2c0
#define I2C_TIMEOUT_US 2000
#define ADDR_STUSB4500 0x28
#define ADDR_ADS1015 0x48

#define WATCHDOG_MS 2000
#define BLINK_MS 250
#define RAIL_SETTLE_MS 100
#define HUB_RESET_MS 100
#define FLASH_TEST_OFFSET (PICO_FLASH_SIZE_BYTES - FLASH_SECTOR_SIZE)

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

// `nUSB_J_B_EN` drives P-FET Q1 whose gate R10 pulls up to 5V: off = Hi-Z (gate at 5V), on = low.
// VBUS_HIGH drives 3.3V instead, only to test whether Q1 stays partly open.
enum vbus_state { VBUS_OFF, VBUS_ON, VBUS_HIGH };
static enum vbus_state vbus = VBUS_OFF;
static const char *vbus_name[] = {"off", "on", "off-3v3"};

static void vbus_set(enum vbus_state st) {
    vbus = st;
    if (st == VBUS_OFF) {
        gpio_set_dir(PIN_USB_J_B_EN, GPIO_IN);
    } else {
        gpio_put(PIN_USB_J_B_EN, st == VBUS_HIGH);
        gpio_set_dir(PIN_USB_J_B_EN, GPIO_OUT);
    }
}

static void rails_init(void) {
    const uint en[] = {PIN_VIN_EN, PIN_5V_EN, PIN_3V3_EN};
    for (uint i = 0; i < 3; i++) {
        gpio_init(en[i]);
        gpio_disable_pulls(en[i]);  // R87/R18/R81 4.7k pull-downs
        gpio_put(en[i], 0);
        gpio_set_dir(en[i], GPIO_OUT);
    }
    gpio_init(PIN_USB_J_B_EN);
    gpio_disable_pulls(PIN_USB_J_B_EN);  // the reset pull-down would half-open Q1
    vbus_set(VBUS_OFF);
}

static void rails_off(void) {
    gpio_put(PIN_VIN_EN, 0);
    gpio_put(PIN_5V_EN, 0);
    gpio_put(PIN_3V3_EN, 0);
    vbus_set(VBUS_OFF);
}

static void inputs_report(void) {
    printf("inputs: HOST_ALIVE=%d PG_TPS=%d nDUT_FAULT=%d nUSB_J_B_FAULT=%d nHEARTBEAT=%d",
           gpio_get(PIN_HOST_ALIVE), gpio_get(PIN_PG_TPS), gpio_get(PIN_DUT_FAULT),
           gpio_get(PIN_USB_J_B_FAULT), gpio_get(PIN_HEARTBEAT));
}

static void rails_report(void) {
    printf("rails: VIN_EN=%d 5V_EN=%d 3V3_EN=%d VBUS_J_B=%s\n", gpio_get_out_level(PIN_VIN_EN),
           gpio_get_out_level(PIN_5V_EN), gpio_get_out_level(PIN_3V3_EN), vbus_name[vbus]);
}

// Short report after a rail change: what was switched and what the board sees.
static void rails_changed(void) {
    sleep_ms(RAIL_SETTLE_MS);
    rails_report();
    inputs_report();
    printf("\n");
    ads_report();
}

// RP2350-E9 (A2 only): a pad pulled high, then switched to pull-down, stays near 2.2V and reads 1.
static bool e9_present(void) {
    gpio_init(PIN_E9_TEST);
    gpio_pull_up(PIN_E9_TEST);
    sleep_ms(1);
    gpio_pull_down(PIN_E9_TEST);
    sleep_ms(10);
    bool stuck = gpio_get(PIN_E9_TEST);
    gpio_deinit(PIN_E9_TEST);
    return stuck;
}

static void chip_info(void) {
    uint32_t id = sysinfo_hw->chip_id;
    printf("\nchip: CHIP_ID 0x%08lx (part 0x%04lx, rev field %lu), stepping A%u, package %s\n",
           (unsigned long)id, (unsigned long)((id >> 12) & 0xffff), (unsigned long)(id >> 28),
           rp2350_chip_version(), sysinfo_hw->package_sel ? "QFN-60" : "QFN-80");
    printf("E9 test on GPIO14: %s\n", e9_present() ? "pad stuck high, E9 present" : "pad reads 0, no E9");

    uint8_t tx[4] = {0x9f, 0, 0, 0}, rx[4];
    uint8_t uid[FLASH_UNIQUE_ID_SIZE_BYTES];
    uint32_t irq = save_and_disable_interrupts();
    flash_do_cmd(tx, rx, 4);
    restore_interrupts(irq);
    flash_get_unique_id(uid);
    printf("flash: JEDEC %02x %02x %02x", rx[1], rx[2], rx[3]);
    if (rx[3] >= 0x10 && rx[3] <= 0x20) {
        printf(" (%lu KB)", (unsigned long)((1ul << rx[3]) / 1024));
    }
    printf(", unique ID ");
    for (uint i = 0; i < FLASH_UNIQUE_ID_SIZE_BYTES; i++) {
        printf("%02x", uid[i]);
    }
    extern char __flash_binary_end;
    printf(", firmware %lu KB of %u KB\n",
           (unsigned long)(((uintptr_t)&__flash_binary_end - XIP_BASE) / 1024), PICO_FLASH_SIZE_BYTES / 1024);
}

static uint8_t flash_pattern(uint page, uint i) {
    return (uint8_t)((page * 31 + i * 7) ^ 0xa5);
}

static bool flash_check(const uint8_t *p, bool erased) {
    for (uint page = 0; page < FLASH_SECTOR_SIZE / FLASH_PAGE_SIZE; page++) {
        for (uint i = 0; i < FLASH_PAGE_SIZE; i++) {
            uint8_t want = erased ? 0xff : flash_pattern(page, i);
            if (p[page * FLASH_PAGE_SIZE + i] != want) {
                printf(" mismatch at +0x%x: 0x%02x != 0x%02x", page * FLASH_PAGE_SIZE + i,
                       p[page * FLASH_PAGE_SIZE + i], want);
                return false;
            }
        }
    }
    return true;
}

// Erase, program and verify the last 4KB sector, then erase it again; firmware stays untouched.
static void flash_test(void) {
    extern char __flash_binary_end;
    const uint8_t *xip = (const uint8_t *)(XIP_BASE + FLASH_TEST_OFFSET);
    static uint8_t page_buf[FLASH_PAGE_SIZE];
    if ((uintptr_t)&__flash_binary_end - XIP_BASE > FLASH_TEST_OFFSET) {
        printf("\nflash test: firmware reaches the test sector, skipped\n");
        return;
    }
    printf("\nflash test at 0x%06x:", FLASH_TEST_OFFSET);
    watchdog_update();
    absolute_time_t t0 = get_absolute_time();
    uint32_t irq = save_and_disable_interrupts();
    flash_range_erase(FLASH_TEST_OFFSET, FLASH_SECTOR_SIZE);
    restore_interrupts(irq);
    printf(" erase %lums", (unsigned long)(absolute_time_diff_us(t0, get_absolute_time()) / 1000));
    bool ok = flash_check(xip, true);

    for (uint page = 0; ok && page < FLASH_SECTOR_SIZE / FLASH_PAGE_SIZE; page++) {
        for (uint i = 0; i < FLASH_PAGE_SIZE; i++) {
            page_buf[i] = flash_pattern(page, i);
        }
        irq = save_and_disable_interrupts();
        flash_range_program(FLASH_TEST_OFFSET + page * FLASH_PAGE_SIZE, page_buf, FLASH_PAGE_SIZE);
        restore_interrupts(irq);
    }
    ok = ok && flash_check(xip, false);
    printf(ok ? ", program + verify OK" : ", FAIL");

    watchdog_update();
    irq = save_and_disable_interrupts();
    flash_range_erase(FLASH_TEST_OFFSET, FLASH_SECTOR_SIZE);
    restore_interrupts(irq);
    printf(", sector erased again\n");
}

// R88 10k pulls `nHUB_RESET` to the CM5 3V3: drive it low only, then release to Hi-Z, never high.
static void hub_reset_pulse(void) {
    if (!host_alive()) {
        return;
    }
    gpio_init(PIN_HUB_RESET);
    gpio_disable_pulls(PIN_HUB_RESET);
    gpio_put(PIN_HUB_RESET, 0);
    gpio_set_dir(PIN_HUB_RESET, GPIO_OUT);
    sleep_ms(HUB_RESET_MS);
    gpio_set_dir(PIN_HUB_RESET, GPIO_IN);
    sleep_ms(5);  // C69 0.1uF with R88 10k, tau = 1ms
    printf("\nnHUB_RESET: held low %dms, released, line reads %d\n", HUB_RESET_MS, gpio_get(PIN_HUB_RESET));
}

static void help(void) {
    printf("\npinbot console\n"
           "  s, Enter  full status\n"
           "  1         toggle VIN_EN   (VIN_SW, TP10)\n"
           "  2         toggle 5V_EN    (5V_SW, TP18)\n"
           "  3         toggle 3V3_EN   (3V3_SW, TP11)\n"
           "  4         toggle VBUS J_B (J15 pin 29): on = GPIO5 low, off = Hi-Z\n"
           "  5         VBUS J_B off by driving GPIO5 to 3.3V (Q1 partial-open test)\n"
           "  0         all rails off\n"
           "  i         chip stepping, E9 test, flash ID\n"
           "  f         flash erase/program/verify on the last 4KB sector\n"
           "  r         nHUB_RESET pulse, 100ms low (hub drops off USB and comes back)\n"
           "  h         help\n");
}

static void report(void) {
    uint32_t edges = heartbeat_edges;
    heartbeat_edges = 0;
    printf("\n--- pinbot console, uptime %lus ---\n", (unsigned long)(to_ms_since_boot(get_absolute_time()) / 1000));
    rails_report();
    inputs_report();
    printf(" edges=%lu (since last s)\n", (unsigned long)edges);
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
    rails_init();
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
        } else if (c >= '1' && c <= '3') {
            uint pin = PIN_VIN_EN + (c - '1');
            gpio_put(pin, !gpio_get_out_level(pin));
            rails_changed();
        } else if (c == '4') {
            vbus_set(vbus == VBUS_ON ? VBUS_OFF : VBUS_ON);
            rails_changed();
        } else if (c == '5') {
            vbus_set(VBUS_HIGH);
            rails_changed();
        } else if (c == '0') {
            rails_off();
            rails_changed();
        } else if (c == 'i') {
            chip_info();
        } else if (c == 'f') {
            flash_test();
        } else if (c == 'r') {
            hub_reset_pulse();
        } else if (c != PICO_ERROR_TIMEOUT && c != '\n') {
            printf("unknown command, h for help\n");
        }
    }
}
