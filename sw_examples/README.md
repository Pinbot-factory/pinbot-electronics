# RP2354 test firmware

pico-sdk (C) examples for the RP2354B supervisor of Pinbot CM5 rev 1.1. Built and flashed on CM5 itself, no SWD needed.

## CM5 setup

Raspberry Pi OS 64-bit, internet access.
```
sudo apt update
sudo apt install -y git cmake build-essential pkg-config python3 libusb-1.0-0-dev \
    gcc-arm-none-eabi libnewlib-arm-none-eabi libstdc++-arm-none-eabi-newlib

mkdir -p ~/pico && cd ~/pico
git clone --depth 1 https://github.com/raspberrypi/pico-sdk.git
git -C pico-sdk submodule update --init --depth 1
echo 'export PICO_SDK_PATH=$HOME/pico/pico-sdk' >> ~/.bashrc
export PICO_SDK_PATH=$HOME/pico/pico-sdk

# picotool from source: the apt package may not support RP2350
git clone --depth 1 https://github.com/raspberrypi/picotool.git
cmake -S picotool -B picotool/build
cmake --build picotool/build -j4
sudo cmake --install picotool/build
sudo cp picotool/udev/*.rules /etc/udev/rules.d/
sudo udevadm control --reload && sudo udevadm trigger

picotool version
picotool info    # RP2354 in BOOTSEL, works without sudo
```

## Build

```
cd sw_examples
cmake -B build
cmake --build build -j4
```
Output: `build/<example>/<example>.uf2`.

## Flash

RP2354 must be in BOOTSEL (`lsusb` shows `2e8a:000f`):
- blank flash: ROM enters BOOTSEL by itself;
- flashed: hold SW3 BOOTSEL, press and release SW1 RESET, release SW3.

```
picotool load -x build/blink/blink.uf2           # load and run, D12 blinks at 2Hz
picotool load -f -x build/console/console.uf2    # -f reboots into BOOTSEL over USB
```
`-f` needs USB in the running firmware: works with `console`, not with `blink`.

## Safety rules

Each example touches only the GPIO it needs; the rest stay in reset state (Hi-Z, pull-down).
- `PWR_KILL` (GPIO12) = 1 cuts power to everything incl. CM5.
- `nHUB_RESET` (GPIO3) and RP2354 USB only while `HOST_ALIVE` (GPIO4) = 1, otherwise they back-power CM5.
- `VIN_EN`, `5V_EN`, `3V3_EN` (GPIO7–9) and `nUSB_J_B_EN` (GPIO5) power J_B: only as part of a test.
- Watchdog is on in every firmware: a hang resets RP2354, GPIO go back to Hi-Z.

## Examples

| Dir | Does | GPIO |
|---|---|---|
| `blink` | blinks D12 USR | GPIO11 |
| `console` | USB console: status report, J_B rails, chip and flash, hub reset, STUSB4500 NVM, `PWR_KILL`, watchdog, J16 test | out: GPIO3 (0 / Hi-Z), 5 (Hi-Z / 0), 7–9, 11, 12 (`k` only), 16–39 (`j` only). In: GPIO2, 4, 6, 10, 13. I2C0: GPIO0/1 |

## console

D12 steady: waiting for `HOST_ALIVE`, USB off. Blinking: USB on.
```
picocom /dev/ttyACM0    # exit: Ctrl+A, Ctrl+X
```

| Key | Action |
|---|---|
| `s`, Enter | status report |
| `h` | help |
| `1` / `2` / `3` | toggle `VIN_EN` / `5V_EN` / `3V3_EN` |
| `4` | toggle `VBUS` J_B |
| `5` | `VBUS` J_B off by driving GPIO5 to 3.3V |
| `0` | all rails off |
| `i`, `f` | chip info, flash test |
| `r` | `nHUB_RESET` pulse |
| `n`, `w` | STUSB4500 NVM dump, write (asks Y) |
| `k` | `PWR_KILL` pulse (asks Y) |
| `x` | hang, watchdog test (asks Y) |
| `j` | J16 GPIO16–39 walk test and probe |

Every output starts with a blank line and `--- Pinbot console, uptime 42s ---`.

### Status report

```
rails: VIN_EN=0 5V_EN=0 3V3_EN=0 VBUS_J_B=off
inputs: HOST_ALIVE=1 PG_TPS=1 nDUT_FAULT=0 nUSB_J_B_FAULT=1 nHEARTBEAT=0 edges=0 (since last s)
i2c0: 0x28 0x48
ads1015: IMON 0.050V (0.19A) VIN 20.04V 5V 5.01V 3V3_SW 0.00V
stusb4500: id 0x25 | SNK_PDO1 5.00V 1.50A | ... | RDO pos 4 op 1.50A max 1.50A
```
Expected:
- `i2c0`: exactly 0x28 and 0x48.
- `PG_TPS` = 1, `nUSB_J_B_FAULT` = 1.
- `nDUT_FAULT` = 0 while `VIN_EN` = 0: U9 TPS26600 holds `FLT` low when off.
- `VIN` ≈ TP7, `5V` ≈ TP12, `3V3_SW` = 0V.
- `IMON`: check against a USB-C meter; TPS25983 accuracy is specified from 3A only.
- `nHEARTBEAT` = 0 idle: GPIO38 has a 1.8k pull-up on CM5.
- `stusb4500`: `id` 0x21 or 0x25. Register map comes from the ST driver, not the datasheet.
- CM5 off by SW2: RP2354 USB drops, D12 steady. Comes back after CM5 boots.

Heartbeat edges, press `s` first to clear the counter:
```
for i in $(seq 20); do pinctrl set 38 op dh; sleep 0.1; pinctrl set 38 op dl; sleep 0.1; done
```
Then `s`: `edges=40`, `nHEARTBEAT=1`. Release with `pinctrl set 38 ip` (one more edge).

### J_B rails

All rails start off: `VIN_EN`, `5V_EN`, `3V3_EN` = 0, GPIO5 Hi-Z (Q1 gate ≈ 3.6V, closed). Empty J_B, one rail at a time, `0` after each. Measure with 10k to GND: off switches leak to ~1.4V (TP18) and ~5V (`VBUS` J_B) unloaded.

| Key | Rail | Measure | Expected | Console |
|---|---|---|---|---|
| `1` | `VIN_SW` (U9) | TP10, D4 | ≈ VIN | `nDUT_FAULT=1` |
| `2` | `5V_SW` (U16) | TP18, D10 | 5V | `nDUT_FAULT=0` while `VIN_EN=0` |
| `3` | `3V3_SW` (U12) | TP11, D5, J12 | 3.3V | `3V3_SW` ≈ 3.3V |
| `4` | `VBUS` J_B (Q1 → U14 ch B) | J15 pin 29 | 5V, `4` again → 0V | `nUSB_J_B_FAULT=1` |
| `5` | GPIO5 = 3.3V instead of Hi-Z | J15 pin 29 | 0V, else Q1 partly open | |

`IMON` shows the board total; `VIN_SW` and `5V_SW` are not on ADS1015, use a multimeter.

### Chip and flash

- `i`: `CHIP_ID`, stepping (A2/A3/A4), package, flash JEDEC and unique ID, image size. Expected: QFN-80, JEDEC `ef 40 15` (W25Q16JV, 2048KB).
- `i` also tests RP2350-E9 on unconnected GPIO14: pull up, then pull down. Reads 1 on A2 (E9 present), 0 on A3/A4.
- `f`: erase, program, verify and erase the last 4KB flash sector; firmware untouched. Expected: `program + verify OK`.

### STUSB4500 NVM

`n`: read-only dump of 5 × 8 bytes and SNK_PDO1–3 decode. Access sequence from `usb-c/STUSB4500` `NVM_Flasher/Src/NVM/USBPD_CUST_NVM_API.c`, current codes from datasheet Table 16/17.
```
nvm sector 0: 00 00 b0 aa 00 45 00 00
...
nvm: SNK_PDO count 3 | SNK_PDO1 5.00V 1.50A | SNK_PDO2 15.00V 1.50A | SNK_PDO3 20.00V 1.00A
```
Must match `stusb4500:` in `s`. Save the dump as a backup before any write.

`w`: SNK_PDO3 1.0A → 3.0A (sector 3, byte 5: `35` → `b5`). The board A NVM backup is built into the firmware.
- Writes nothing if NVM differs from the backup or is already 3.0A.
- `Y` writes, any other key or 15s cancels. Erases, rewrites all 5 sectors, reads back and verifies.
- After `nvm write OK`: shut CM5 down, replug the charger, `s` shows `SNK_PDO3 20.00V 3.00A`.
- On `FAILED` keep power and repeat `w`: the backup check is off until RP2354 reboots.

### Hub reset

`r`: `nHUB_RESET` (GPIO3) low for 100ms, then Hi-Z; R88 10k pulls it to CM5 3V3. Never driven high. Remove flash drives first.
```
dmesg -w    # on CM5, second terminal
```
Expected: hub `0424:2514` and devices on J5, J4, J9 drop and re-enumerate in ~1s, console stays (RP2354 USB bypasses the hub), `line reads 1`.

### PWR_KILL

`k`, `Y`: GPIO12 = 1 for 3s, Q4 pulls eFuse IC1 `EN` low, everything but the always-on RP2354 domain goes off. R96 then holds GPIO12 low and the board comes back.
1. `sync` on CM5, then `k`, `Y`. Console and SSH drop.
2. D8 and D7 off for 3s, TP16 = 0V. Then D12 steady until CM5 boots.
3. After boot: `boot: CHIP_RESET ..., then watchdog reboot by firmware, last PWR_KILL: HOST_ALIVE dropped ...ms`.

If `HOST_ALIVE` stays high for 3s, the console prints `the veto did not work`.

`CHIP_RESET` holds the last chip-level reset: `POR`/`BOR` RP2354 power loss, `RUN_LOW` `nRUN` (SW1 or CM5 via Q3). The SDK watchdog resets via PSM and does not change it, so it is printed separately from `REASON` and scratch.

### Watchdog

`x`, `Y`: firmware stops feeding the watchdog.
1. `3`: TP11 = 3.3V.
2. `x`, `Y`: D12 freezes, `/dev/ttyACM0` drops and returns after 2s.
3. TP11 = 0V.
4. `boot: CHIP_RESET ..., then watchdog timeout (firmware hung)`. After `k` or `HOST_ALIVE` loss: `then watchdog reboot by firmware`.

### J16 test

`j`, J16 unplugged:
1. Walk test: stuck lines against both pulls, then each line driven against the others. Expected: `walk: 24 lines OK, no stuck lines or shorts`.
2. Probe: touch each J16 signal pin with a wire from J16 GND, each hit prints `GPIO23 (J16 pin 27), 5/24`. Any key ends. Expected: `probe: seen 24/24`.

D12 does not blink during the probe. GPIO16–39 return to reset state on exit.

## Gadget on J2

CM5 shows up on a Mac via J2 as NCM network, ACM serial and a 16MB disk. Built with configfs, nothing installed, gone after reboot.

Board A limits:
- full-speed only (`max_speed` in the script), auto mode loops resets on the Mac;
- USB-A ↔ USB-C cable; C↔C does not work, R39/R40 (`Rd` on J2 CC) are DNP.

Once, in `/boot/firmware/config.txt`, section `[cm5]`: `dtoverlay=dwc2,dr_mode=host` → `dtoverlay=dwc2,dr_mode=peripheral`, reboot.
```
ls /sys/class/udc    # 1000480000.usb
```

`~/gadget.sh`:
```bash
#!/bin/bash
set -e
modprobe libcomposite
dd if=/dev/zero of=/tmp/pinbot.img bs=1M count=16
mkfs.vfat -n PINBOT /tmp/pinbot.img
G=/sys/kernel/config/usb_gadget/pinbot
mkdir $G && cd $G
echo full-speed > max_speed
echo 0x1d6b > idVendor; echo 0x0104 > idProduct
echo 0xEF > bDeviceClass; echo 0x02 > bDeviceSubClass; echo 0x01 > bDeviceProtocol
mkdir -p strings/0x409 configs/c.1
echo Pinbot > strings/0x409/product
mkdir functions/ncm.usb0 functions/acm.usb0 functions/mass_storage.usb0
echo /tmp/pinbot.img > functions/mass_storage.usb0/lun.0/file
for f in ncm.usb0 acm.usb0 mass_storage.usb0; do ln -s functions/$f configs/c.1/; done
ls /sys/class/udc > UDC
```
A second run fails on `mkdir`: the gadget already exists.

Run and check (CM5):
```
sudo bash ~/gadget.sh
# plug J2 into the Mac
cat /sys/class/udc/*/state    # configured
```
`not attached` with `new device is high-speed` / `full-speed` looping in `dmesg`: `max_speed` line is missing.

Network:
```
# CM5
cat /sys/kernel/config/usb_gadget/pinbot/functions/ncm.usb0/host_addr    # Mac-side MAC
sudo nmcli dev set usb0 managed no
sudo ip addr add 10.55.0.1/24 dev usb0
sudo ip link set usb0 up
# Mac
ifconfig | grep -B4 '<MAC>'    # interface enX above the ether line
sudo ifconfig enX 10.55.0.2/24
ssh <user>@10.55.0.1
```

Serial:
```
sudo systemctl start serial-getty@ttyGS0    # CM5
screen /dev/tty.usbmodem* 115200            # Mac, exit: Ctrl+A, K
```

Disk: `PINBOT` appears in Finder. The image lives in `/tmp`. To read it on CM5, eject `PINBOT` in Finder first, then:
```
sudo mount -o loop,ro /tmp/pinbot.img /mnt
ls /mnt
sudo umount /mnt
```
Mount `ro` only while the Mac holds the disk; remount to see new writes.

Disable: reboot CM5. `dr_mode=peripheral` may stay, J2 is device-only by the requirements.

## Hub port power

```
sudo apt install -y uhubctl
sudo uhubctl                              # find hub 0424:2514 and its -l location
sudo uhubctl -l <hub> -p 1 -a off         # -a on to restore
```
- `-p 1` J5, `-p 2` J4, `-p 3` J9. `-p 4` (J_B) does nothing: `PRTPWR4` is unconnected, RP2354 drives `VBUS` J_B.
- Use `-l` of hub `2514` only: the CM5 root hub may drop the RP2354 USB link.
- After `off` port `VBUS` drops to ~2.5V and decays for minutes: the 220uF port caps have no discharge path.
