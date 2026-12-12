// USB console for the Pinbot CM5 supervisor RP2354B.
// USB is enabled only while `HOST_ALIVE` (GPIO4) is high; when it drops the chip
// reboots via the watchdog and waits for CM5 again with USB off.
// Prints supervisor inputs, an I2C_SYS scan, ADS1015 telemetry and STUSB4500 state,
// and switches the J_B rails one by one on command (h = help). All rails start off.
// `i` shows chip stepping and flash ID, `f` erases and rewrites the last flash sector.
// `r` pulses `nHUB_RESET` low and releases it to Hi-Z, `k` pulses `PWR_KILL` after a typed Y.
// `n` dumps the STUSB4500 NVM, `w` sets SNK_PDO3 to 3.0A after a typed Y; nothing else
// writes the NVM, and `w` refuses unless the NVM matches the board A backup.
// `x` hangs the firmware after a typed Y (watchdog test), `j` tests GPIO16-39 on J16.

#include <stdio.h>
#include <string.h>
#include "pico/stdlib.h"
#include "pico/stdio_usb.h"
#include "hardware/flash.h"
#include "hardware/i2c.h"
#include "hardware/structs/powman.h"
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
#define PIN_PWR_KILL 12
#define PIN_PG_TPS 13
#define PIN_E9_TEST 14  // U19 pad 13, not connected on the board

#define I2C_SYS i2c0
#define I2C_TIMEOUT_US 2000
#define ADDR_STUSB4500 0x28
#define ADDR_ADS1015 0x48

// STUSB4500 NVM (FTP) access, same sequence as usb-c/STUSB4500 NVM_Flasher/Src/NVM/USBPD_CUST_NVM_API.c.
#define STUSB_RW_BUFFER 0x53
#define STUSB_FTP_PASSWORD_REG 0x95
#define STUSB_FTP_PASSWORD 0x47
#define STUSB_FTP_CTRL_0 0x96
#define STUSB_FTP_CTRL_1 0x97
#define FTP_PWR 0x80
#define FTP_RST_N 0x40
#define FTP_REQ 0x10
#define FTP_OP_READ 0x00
#define FTP_OP_WRITE_PL 0x01
#define FTP_OP_WRITE_SER 0x02
#define FTP_OP_ERASE_SECTOR 0x05
#define FTP_OP_PROG_SECTOR 0x06
#define FTP_OP_SOFT_PROG_SECTOR 0x07
#define FTP_SER_ALL 0xf8  // erase mask: all five sectors
#define FTP_TIMEOUT_MS 500
#define NVM_SECTORS 5
#define NVM_SECTOR_BYTES 8
#define NVM_PDO3_SECTOR 3
#define NVM_PDO3_BYTE 5
#define NVM_PDO3_3A0 0xb5  // I_SNK_PDO3 code 11 (3.0A) in the high nibble
#define NVM_CONFIRM_MS 15000

// Board A NVM before any write, see bringup-notes.md.
static const uint8_t nvm_backup[NVM_SECTORS][NVM_SECTOR_BYTES] = {
    {0x00, 0x00, 0xb0, 0xab, 0x00, 0x45, 0x00, 0x00},
    {0x10, 0x40, 0x9c, 0x1c, 0xff, 0x01, 0x3c, 0xdf},
    {0x02, 0x40, 0x0f, 0x00, 0x32, 0x00, 0xfc, 0xf1},
    {0x00, 0x19, 0x56, 0xaf, 0xf5, 0x35, 0x5f, 0x00},
    {0x00, 0x4b, 0x90, 0x21, 0x43, 0x00, 0x40, 0xfb},
};

#define WATCHDOG_MS 2000
#define BLINK_MS 250
#define RAIL_SETTLE_MS 100
#define HUB_RESET_MS 100
#define KILL_HOLD_MS 3000
#define KILL_MAGIC 0x4b494c4cu  // "KILL" in watchdog scratch[0]: report after the reboot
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

static bool reg_write(uint8_t addr, uint8_t reg, uint8_t val) {
    uint8_t b[2] = {reg, val};
    return i2c_write_timeout_us(I2C_SYS, addr, b, 2, false, I2C_TIMEOUT_US) == 2;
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

// `nUSB_J_B_EN` drives P-FET Q1 (R10 to 5V): off = Hi-Z (gate clamps at 3.6V, Q1 closed), on = low.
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
    printf("chip: CHIP_ID 0x%08lx (part 0x%04lx, rev field %lu), stepping A%u, package %s\n",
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
        printf("flash test: firmware reaches the test sector, skipped\n");
        return;
    }
    printf("flash test at 0x%06x:", FLASH_TEST_OFFSET);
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

static bool stusb_ftp(uint8_t ctrl0) {
    return reg_write(ADDR_STUSB4500, STUSB_FTP_CTRL_0, ctrl0);
}

// Run one FTP opcode and wait until the chip clears REQ.
static bool ftp_cmd(uint8_t ctrl1, uint sector) {
    if (!reg_write(ADDR_STUSB4500, STUSB_FTP_CTRL_1, ctrl1) ||
        !stusb_ftp(FTP_PWR | FTP_RST_N | FTP_REQ | sector)) {
        return false;
    }
    for (int i = 0; i < FTP_TIMEOUT_MS; i++) {
        uint8_t ctrl0;
        if (!reg_read(ADDR_STUSB4500, STUSB_FTP_CTRL_0, &ctrl0, 1)) {
            return false;
        }
        if (!(ctrl0 & FTP_REQ)) {
            return true;
        }
        watchdog_update();
        sleep_ms(1);
    }
    return false;
}

static bool ftp_open(bool for_write) {
    return reg_write(ADDR_STUSB4500, STUSB_FTP_PASSWORD_REG, STUSB_FTP_PASSWORD) &&
           (!for_write || reg_write(ADDR_STUSB4500, STUSB_RW_BUFFER, 0)) &&
           stusb_ftp(0) && stusb_ftp(FTP_PWR | FTP_RST_N);
}

static void ftp_close(void) {
    uint8_t b[3] = {STUSB_FTP_CTRL_0, FTP_RST_N, 0};
    i2c_write_timeout_us(I2C_SYS, ADDR_STUSB4500, b, 3, false, I2C_TIMEOUT_US);
    reg_write(ADDR_STUSB4500, STUSB_FTP_PASSWORD_REG, 0);
}

static bool nvm_read_all(uint8_t nvm[NVM_SECTORS][NVM_SECTOR_BYTES]) {
    bool ok = ftp_open(false);
    for (uint s = 0; ok && s < NVM_SECTORS; s++) {
        ok = stusb_ftp(FTP_PWR | FTP_RST_N) && ftp_cmd(FTP_OP_READ, s) &&
             reg_read(ADDR_STUSB4500, STUSB_RW_BUFFER, nvm[s], NVM_SECTOR_BYTES) && stusb_ftp(0);
    }
    ftp_close();
    return ok;
}

// Erase all sectors, then program each one from its 8-byte image; FTP must be open for write.
static bool nvm_program_all(const uint8_t nvm[NVM_SECTORS][NVM_SECTOR_BYTES]) {
    bool ok = ftp_cmd(FTP_SER_ALL | FTP_OP_WRITE_SER, 0) && ftp_cmd(FTP_OP_SOFT_PROG_SECTOR, 0) &&
              ftp_cmd(FTP_OP_ERASE_SECTOR, 0);
    for (uint s = 0; ok && s < NVM_SECTORS; s++) {
        uint8_t b[1 + NVM_SECTOR_BYTES] = {STUSB_RW_BUFFER};
        memcpy(b + 1, nvm[s], NVM_SECTOR_BYTES);
        ok = i2c_write_timeout_us(I2C_SYS, ADDR_STUSB4500, b, sizeof b, false, I2C_TIMEOUT_US) == sizeof b &&
             stusb_ftp(FTP_PWR | FTP_RST_N) && ftp_cmd(FTP_OP_WRITE_PL, 0) && ftp_cmd(FTP_OP_PROG_SECTOR, s);
    }
    return ok;
}

static float nvm_current(uint code) {
    return code < 11 ? 0.25f * code + 0.25f : 0.5f * code - 2.5f;
}

static void nvm_print(const uint8_t nvm[NVM_SECTORS][NVM_SECTOR_BYTES]) {
    for (uint s = 0; s < NVM_SECTORS; s++) {
        printf("nvm sector %u:", s);
        for (uint i = 0; i < NVM_SECTOR_BYTES; i++) {
            printf(" %02x", nvm[s][i]);
        }
        printf("\n");
    }
    const uint8_t *s3 = nvm[3], *s4 = nvm[4];
    uint code[3] = {s3[2] >> 4, s3[4] & 0x0f, s3[5] >> 4};
    uint mv50[3] = {100, ((s4[0] >> 6) | (s4[1] << 2)) & 0x3ff, s4[2] | ((s4[3] & 0x03) << 8)};
    uint flex = (s4[3] >> 2) | ((s4[4] & 0x0f) << 6);
    printf("nvm: SNK_PDO count %u", (s3[2] >> 1) & 0x03);
    for (uint i = 0; i < 3; i++) {
        printf(" | SNK_PDO%u %.2fV ", i + 1, mv50[i] * 0.05f);
        if (code[i]) {
            printf("%.2fA", nvm_current(code[i]));
        } else {
            printf("FLEX %.2fA", flex * 0.01f);
        }
    }
    printf("\n");
}

static void nvm_dump(void) {
    uint8_t nvm[NVM_SECTORS][NVM_SECTOR_BYTES];
    if (nvm_read_all(nvm)) {
        nvm_print(nvm);
    } else {
        printf("stusb4500 nvm: read ERR\n");
    }
}

static bool confirm_yes(const char *action) {
    printf("type Y to %s, any other key cancels (%ds)\n", action, NVM_CONFIRM_MS / 1000);
    absolute_time_t end = make_timeout_time_ms(NVM_CONFIRM_MS);
    while (!time_reached(end)) {
        watchdog_update();
        int c = getchar_timeout_us(10 * 1000);
        if (c != PICO_ERROR_TIMEOUT && c != '\n') {
            return c == 'Y';
        }
    }
    return false;
}

// Set SNK_PDO3 to 3.0A: only from the known backup image (or to retry a failed write in this boot).
static void nvm_write_pdo3(void) {
    static bool write_started;
    uint8_t cur[NVM_SECTORS][NVM_SECTOR_BYTES], want[NVM_SECTORS][NVM_SECTOR_BYTES];
    memcpy(want, nvm_backup, sizeof want);
    want[NVM_PDO3_SECTOR][NVM_PDO3_BYTE] = NVM_PDO3_3A0;

    if (!nvm_read_all(cur)) {
        printf("nvm write: read ERR, nothing written\n");
        return;
    }
    if (memcmp(cur, want, sizeof want) == 0) {
        printf("nvm write: already done, SNK_PDO3 is 3.00A\n");
        return;
    }
    if (!write_started && memcmp(cur, nvm_backup, sizeof cur) != 0) {
        nvm_print(cur);
        printf("nvm write: NVM differs from the board A backup, nothing written\n");
        return;
    }
    printf("nvm write: sector %u byte %u 0x%02x -> 0x%02x (SNK_PDO3 1.00A -> 3.00A),\n"
           "all 5 sectors are erased and rewritten, the rest stays as in the backup\n",
           NVM_PDO3_SECTOR, NVM_PDO3_BYTE, cur[NVM_PDO3_SECTOR][NVM_PDO3_BYTE], NVM_PDO3_3A0);
    if (!confirm_yes("write")) {
        printf("cancelled, nothing written\n");
        return;
    }
    write_started = true;
    bool ok = ftp_open(true) && nvm_program_all(want);
    ftp_close();
    bool read_ok = nvm_read_all(cur);
    if (read_ok) {
        nvm_print(cur);
    }
    if (ok && read_ok && memcmp(cur, want, sizeof want) == 0) {
        printf("nvm write OK. Shut down CM5, replug the charger, then s: SNK_PDO3 20.00V 3.00A\n");
    } else {
        printf("nvm write FAILED (%s). Keep the board powered and run w again\n",
               !ok ? "FTP command" : !read_ok ? "readback" : "readback mismatch");
    }
}

// GPIO12 = 1 opens Q4 and pulls the eFuse EN low: everything but the always-on domain loses power.
// The time until `HOST_ALIVE` drops goes to watchdog scratch, then the chip reboots and waits for CM5.
static void pwr_kill_pulse(void) {
    printf("PWR_KILL: GPIO12 = 1 for %dms closes the eFuse, CM5 loses power and boots again.\n"
           "Run sync on CM5 first. When CM5 is back, open the console: it prints the result.\n", KILL_HOLD_MS);
    if (!confirm_yes("pulse")) {
        printf("cancelled\n");
        return;
    }
    stdio_flush();
    sleep_ms(50);
    gpio_init(PIN_PWR_KILL);
    gpio_disable_pulls(PIN_PWR_KILL);  // R96 pull-down
    gpio_put(PIN_PWR_KILL, 1);
    gpio_set_dir(PIN_PWR_KILL, GPIO_OUT);
    absolute_time_t t0 = get_absolute_time();
    int64_t drop_ms = -1, t_ms = 0;
    while (t_ms < KILL_HOLD_MS) {
        watchdog_update();
        t_ms = absolute_time_diff_us(t0, get_absolute_time()) / 1000;
        if (drop_ms < 0 && !host_alive()) {
            drop_ms = t_ms;
        }
    }
    gpio_put(PIN_PWR_KILL, 0);
    gpio_set_dir(PIN_PWR_KILL, GPIO_IN);
    if (drop_ms < 0) {
        printf("PWR_KILL: released after %dms, HOST_ALIVE stayed 1, the veto did not work\n", KILL_HOLD_MS);
        return;
    }
    watchdog_hw->scratch[0] = KILL_MAGIC;
    watchdog_hw->scratch[1] = (uint32_t)drop_ms;
    watchdog_reboot(0, 0, 1);
    while (true) {
    }
}

// Stop feeding the watchdog: it resets the chip in WATCHDOG_MS and all GPIO go back to Hi-Z.
static void hang(void) {
    printf("hang: the watchdog resets RP2354 in %dms, rails J_B go off, the console reconnects\n", WATCHDOG_MS);
    if (!confirm_yes("hang")) {
        printf("cancelled\n");
        return;
    }
    stdio_flush();
    while (true) {
    }
}

#define JA_FIRST 16
#define JA_COUNT 24
#define JA_SETTLE_US 50
// J16 pin of GPIO16..39, from the PCB; GND pins sit between every 3 signals.
static const uint8_t ja_pin[JA_COUNT] = {38, 37, 36, 33, 32, 31, 28, 27, 26, 23, 22, 21,
                                         18, 17, 16, 13, 12, 11, 8,  7,  6,  3,  2,  1};

// Precharge to the pull level first: with E9 a pulled-down input that was high stays high.
static void ja_inputs(bool pull_up) {
    for (uint i = 0; i < JA_COUNT; i++) {
        uint g = JA_FIRST + i;
        gpio_init(g);
        gpio_set_pulls(g, pull_up, !pull_up);
        gpio_put(g, pull_up);
        gpio_set_dir(g, GPIO_OUT);
    }
    busy_wait_us(JA_SETTLE_US);
    for (uint i = 0; i < JA_COUNT; i++) {
        gpio_set_dir(JA_FIRST + i, GPIO_IN);
    }
    busy_wait_us(JA_SETTLE_US);
}

static void ja_release(void) {
    for (uint i = 0; i < JA_COUNT; i++) {
        gpio_set_pulls(JA_FIRST + i, false, true);
        gpio_deinit(JA_FIRST + i);
    }
}

// Stuck lines against both pulls, then each line driven against the pulls of all others.
static void ja_walk(void) {
    uint32_t stuck = 0;
    uint errors = 0;
    for (int up = 1; up >= 0; up--) {
        ja_inputs(up);
        for (uint i = 0; i < JA_COUNT; i++) {
            if (gpio_get(JA_FIRST + i) != (bool)up) {
                printf("  GPIO%u (J16 pin %u) stuck %s\n", JA_FIRST + i, ja_pin[i], up ? "low" : "high");
                stuck |= 1u << i;
                errors++;
            }
        }
        for (uint i = 0; i < JA_COUNT; i++) {
            if (stuck & (1u << i)) {
                continue;
            }
            uint g = JA_FIRST + i;
            gpio_put(g, !up);
            gpio_set_dir(g, GPIO_OUT);
            busy_wait_us(JA_SETTLE_US);
            for (uint k = i + 1; k < JA_COUNT; k++) {
                if (!(stuck & (1u << k)) && gpio_get(JA_FIRST + k) != (bool)up) {
                    printf("  GPIO%u (J16 pin %u) - GPIO%u (J16 pin %u) short\n", g, ja_pin[i], JA_FIRST + k,
                           ja_pin[k]);
                    errors++;
                }
            }
            gpio_put(g, up);
            busy_wait_us(JA_SETTLE_US);
            gpio_set_dir(g, GPIO_IN);
        }
        watchdog_update();
    }
    if (errors == 0) {
        printf("walk: %d lines OK, no stuck lines or shorts\n", JA_COUNT);
    } else {
        printf("walk: %u errors\n", errors);
    }
}

// Lines pulled up; a wire from J16 GND touched to each signal pin marks it seen.
static void ja_probe(void) {
    ja_inputs(true);
    uint32_t seen = 0, skip = 0;
    for (uint i = 0; i < JA_COUNT; i++) {
        if (!gpio_get(JA_FIRST + i)) {
            skip |= 1u << i;
            printf("  GPIO%u (J16 pin %u) low before touching, skipped\n", JA_FIRST + i, ja_pin[i]);
        }
    }
    printf("probe: touch each J16 signal pin with a wire from J16 GND, any key ends\n");
    while (true) {
        check_host();
        watchdog_update();
        for (uint i = 0; i < JA_COUNT; i++) {
            uint32_t bit = 1u << i;
            if (!(seen & bit) && !(skip & bit) && !gpio_get(JA_FIRST + i)) {
                seen |= bit;
                printf("  GPIO%u (J16 pin %u), %d/%d\n", JA_FIRST + i, ja_pin[i], __builtin_popcount(seen), JA_COUNT);
            }
        }
        if (getchar_timeout_us(10 * 1000) != PICO_ERROR_TIMEOUT) {
            break;
        }
    }
    printf("probe: seen %d/%d\n", __builtin_popcount(seen), JA_COUNT);
    for (uint i = 0; i < JA_COUNT; i++) {
        if (!(seen & (1u << i))) {
            printf("  missing GPIO%u (J16 pin %u)\n", JA_FIRST + i, ja_pin[i]);
        }
    }
    ja_release();
}

static uint32_t boot_chip_reset;
// The SDK watchdog resets via PSM only, so CHIP_RESET keeps the previous chip-level cause.
static bool boot_wdt, boot_wdt_timeout;  // timeout: hung, not watchdog_reboot() by the firmware
static int64_t last_kill_ms = -1;

// Scratch survives watchdog reboots (also those on `HOST_ALIVE` loss) and clears on power-on.
static void boot_info_init(void) {
    boot_chip_reset = powman_hw->chip_reset;
    boot_wdt = watchdog_caused_reboot();
    boot_wdt_timeout = watchdog_enable_caused_reboot();
    if (watchdog_hw->scratch[0] == KILL_MAGIC) {
        last_kill_ms = watchdog_hw->scratch[1];
    }
}

static void boot_info_report(void) {
    static const struct {
        uint32_t bit;
        const char *name;
    } cause[] = {
        {POWMAN_CHIP_RESET_HAD_POR_BITS, "POR"},
        {POWMAN_CHIP_RESET_HAD_BOR_BITS, "BOR"},
        {POWMAN_CHIP_RESET_HAD_RUN_LOW_BITS, "RUN_LOW"},
        {POWMAN_CHIP_RESET_HAD_WATCHDOG_RESET_PSM_BITS | POWMAN_CHIP_RESET_HAD_WATCHDOG_RESET_SWCORE_BITS |
             POWMAN_CHIP_RESET_HAD_WATCHDOG_RESET_POWMAN_BITS | POWMAN_CHIP_RESET_HAD_WATCHDOG_RESET_POWMAN_ASYNC_BITS,
         "WATCHDOG"},
        {POWMAN_CHIP_RESET_HAD_GLITCH_DETECT_BITS, "GLITCH"},
        {POWMAN_CHIP_RESET_HAD_DP_RESET_REQ_BITS, "SWD"},
    };
    printf("boot: CHIP_RESET 0x%08lx", (unsigned long)boot_chip_reset);
    for (uint i = 0; i < count_of(cause); i++) {
        if (boot_chip_reset & cause[i].bit) {
            printf(" %s", cause[i].name);
        }
    }
    if (boot_wdt) {
        printf(", then watchdog %s", boot_wdt_timeout ? "timeout (firmware hung)" : "reboot by firmware");
    }
    if (last_kill_ms >= 0) {
        printf(", last PWR_KILL: HOST_ALIVE dropped %lums after GPIO12 = 1, released after %dms, RP2354 stayed powered\n",
               (unsigned long)last_kill_ms, KILL_HOLD_MS);
    } else {
        printf(", no PWR_KILL since power-on\n");
    }
}

// R88 10k pulls `nHUB_RESET` to the CM5 3V3: drive it low only, then release to Hi-Z, never high.
static void hub_reset_pulse(void) {
    if (!host_alive()) {
        printf("nHUB_RESET: HOST_ALIVE low, skipped\n");
        return;
    }
    gpio_init(PIN_HUB_RESET);
    gpio_disable_pulls(PIN_HUB_RESET);
    gpio_put(PIN_HUB_RESET, 0);
    gpio_set_dir(PIN_HUB_RESET, GPIO_OUT);
    sleep_ms(HUB_RESET_MS);
    gpio_set_dir(PIN_HUB_RESET, GPIO_IN);
    sleep_ms(5);  // C69 0.1uF with R88 10k, tau = 1ms
    printf("nHUB_RESET: held low %dms, released, line reads %d\n", HUB_RESET_MS, gpio_get(PIN_HUB_RESET));
}

static void help(void) {
    printf("commands:\n"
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
           "  n         STUSB4500 NVM dump and SNK_PDO decode (read only)\n"
           "  w         STUSB4500 NVM: SNK_PDO3 -> 3.0A (asks for Y)\n"
           "  k         PWR_KILL pulse, 3s: the whole board but RP2354 goes off (asks for Y)\n"
           "  x         hang the firmware, the watchdog must reset RP2354 (asks for Y)\n"
           "  j         J16 GPIO16-39: walk test, then probe with a GND wire (any key ends)\n"
           "  h         help\n");
}

// Every command output starts with a blank line and this header.
static void banner(void) {
    printf("\n--- Pinbot console, uptime %lus ---\n", (unsigned long)(to_ms_since_boot(get_absolute_time()) / 1000));
}

static void report(void) {
    uint32_t edges = heartbeat_edges;
    heartbeat_edges = 0;
    boot_info_report();
    rails_report();
    inputs_report();
    printf(" edges=%lu (since last s)\n", (unsigned long)edges);
    i2c_scan();
    ads_report();
    stusb_report();
}

int main(void) {
    boot_info_init();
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
            banner();
            help();
            boot_info_report();
        }
        was_connected = connected;

        int c = getchar_timeout_us(10 * 1000);
        if (c == PICO_ERROR_TIMEOUT || c == '\n') {
            continue;
        }
        banner();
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
        } else if (c == 'n') {
            nvm_dump();
        } else if (c == 'w') {
            nvm_write_pdo3();
        } else if (c == 'k') {
            pwr_kill_pulse();
        } else if (c == 'x') {
            hang();
        } else if (c == 'j') {
            ja_walk();
            ja_probe();
        } else {
            printf("unknown command, h for help\n");
        }
    }
}
