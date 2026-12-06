# Тестовые прошивки RP2354

Примеры на pico-sdk (C) для супервизора RP2354B платы Pinbot CM5 rev 1.1. Собираются и заливаются прямо на CM5, без SWD.

## Установка на CM5

Raspberry Pi OS 64-bit, нужен интернет.

1. Пакеты:
    ```
    sudo apt update
    sudo apt install -y git cmake build-essential pkg-config python3 libusb-1.0-0-dev \
        gcc-arm-none-eabi libnewlib-arm-none-eabi libstdc++-arm-none-eabi-newlib
    ```
2. pico-sdk:
    ```
    mkdir -p ~/pico && cd ~/pico
    git clone --depth 1 https://github.com/raspberrypi/pico-sdk.git
    git -C pico-sdk submodule update --init --depth 1
    echo 'export PICO_SDK_PATH=$HOME/pico/pico-sdk' >> ~/.bashrc
    export PICO_SDK_PATH=$HOME/pico/pico-sdk
    ```
3. picotool (из исходников: пакет в apt старый и может не знать RP2350):
    ```
    cd ~/pico
    git clone --depth 1 https://github.com/raspberrypi/picotool.git
    cmake -S picotool -B picotool/build
    cmake --build picotool/build -j4
    sudo cmake --install picotool/build
    sudo cp picotool/udev/*.rules /etc/udev/rules.d/
    sudo udevadm control --reload && sudo udevadm trigger
    ```
4. Проверка: `picotool version`. Если RP2354 в BOOTSEL, то `picotool info` без `sudo` показывает устройство.

## Сборка

Скопировать `sw_examples` на CM5 (`git clone` репозитория или `scp`), затем:
```
cd sw_examples
cmake -B build
cmake --build build -j4
```
Результат: `build/blink/blink.uf2`.

## Заливка

1. RP2354 должен быть в BOOTSEL: `lsusb` показывает `2e8a:000f`.
    - Пустой флеш — ROM уходит в BOOTSEL сам.
    - Флеш уже прошит — зажать SW3 BOOTSEL, нажать и отпустить SW1 RESET, отпустить SW3.
2. `picotool load -x build/blink/blink.uf2`: залить и сразу запустить.
3. D12 мигает с частотой 2Hz.

В `blink` USB выключен, поэтому `picotool load -f` (перезагрузка в BOOTSEL по USB) с ним не работает, только кнопками. С прошивкой `console` работает: `picotool load -f -x build/<пример>/<пример>.uf2`.

## Правила безопасности

Каждый пример трогает только те GPIO, которые ему нужны. Остальные остаются в состоянии после сброса: Hi-Z с подтяжкой вниз.
- `PWR_KILL` (GPIO12) = 1 гасит всё, включая CM5. Ставить только намеренно.
- `nHUB_RESET` (GPIO3) и USB RP2354 включать только при `HOST_ALIVE` (GPIO4) = 1. Иначе через эти линии запитается обесточенная CM5.
- `VIN_EN`, `5V_EN`, `3V3_EN` (GPIO7–9) и `nUSB_J_B_EN` (GPIO5) включают рейлы на J_B — только когда это часть теста.
- В каждой прошивке включён watchdog: зависание сбрасывает RP2354, и GPIO возвращаются в Hi-Z.

## Примеры

| Папка | Что делает | Какие GPIO трогает |
|---|---|---|
| `blink` | мигает D12 USR | GPIO11 |
| `console` | USB-консоль: отчёт по команде (входы супервизора, скан I2C_SYS, ADS1015, STUSB4500), включение рейлов J_B по одному, чип и флеш, сброс хаба, NVM STUSB4500, `PWR_KILL` | выходы: GPIO3 (0 / Hi-Z), GPIO5 (Hi-Z / 0), 7–9, 11, 12 (только `k`). Входы: GPIO2, 4, 6, 10, 13. I2C0: GPIO0/1 |

## console

D12 горит постоянно — ждёт `HOST_ALIVE`, USB выключен. Мигает — USB включён. Вывод на CM5:
```
picocom /dev/ttyACM0
```
Выход: Ctrl+A, Ctrl+X. Команды: `s` или Enter — отчёт, `h` — подсказка, `0`–`5` — рейлы J_B, `i` и `f` — чип и флеш, `r` — сброс хаба, `n` и `w` — NVM STUSB4500, `k` — `PWR_KILL`, `x` — зависание для проверки watchdog (ниже). Вывод каждой команды начинается с пустой строки и шапки `--- Pinbot console, uptime 42s ---`. Отчёт:
```
--- Pinbot console, uptime 42s ---
rails: VIN_EN=0 5V_EN=0 3V3_EN=0 VBUS_J_B=off
inputs: HOST_ALIVE=1 PG_TPS=1 nDUT_FAULT=0 nUSB_J_B_FAULT=1 nHEARTBEAT=0 edges=0 (since last s)
i2c0: 0x28 0x48
ads1015: IMON 0.050V (0.19A) VIN 20.04V 5V 5.01V 3V3_SW 0.00V
stusb4500: id 0x25 | SNK_PDO1 5.00V 1.50A | ... | RDO pos 4 op 1.50A max 1.50A
```

Что сверить:
- `i2c0`: ровно 0x28 и 0x48.
- `PG_TPS` = 1, `nUSB_J_B_FAULT` = 1.
- `nDUT_FAULT` = 0: при выключенном `VIN_EN` U9 TPS26600 сам держит `FLT` низким. Значение 1 ожидается только при `VIN_EN` = 1.
- `VIN` ≈ TP7 (вход до eFuse), `5V` ≈ TP12, `3V3_SW` = 0V (рейл выключен).
- `IMON` по току сверить с USB-C тестером. Точность TPS25983 нормирована от 3A, на малых токах возможен сдвиг.
- `nHEARTBEAT` = 0 в покое: GPIO38 подтянут на модуле CM5 к 3.3V (1.8k), Q3 открыт. 1 — только когда CM5 держит GPIO38 в 0.
- `edges`: нажать `s`, чтобы обнулить счётчик, затем на CM5 `for i in $(seq 20); do pinctrl set 38 op dh; sleep 0.1; pinctrl set 38 op dl; sleep 0.1; done` и снова `s`: 40 фронтов, `nHEARTBEAT` = 1 (цикл кончается на `dl`). Вернуть пин: `pinctrl set 38 ip`, это даст ещё один фронт к следующему `s`.
- `stusb4500`: `id` 0x21 или 0x25. Адреса регистров взяты из публичного драйвера ST, в datasheet их нет. Если `id` другой, остальную строку не принимать на веру.
- Выключить CM5 кнопкой SW2: USB RP2354 пропадает, D12 горит постоянно. После включения CM5 консоль появляется снова.

### Рейлы J_B

После старта все рейлы выключены: `VIN_EN`, `5V_EN`, `3V3_EN` = 0, GPIO5 `nUSB_J_B_EN` в Hi-Z (затвор Q1 ≈ 3.6V, Q1 закрыт). J_B пустой, включать строго по одному, после каждого шага `0`.

| Команда | Что включает | Где мерить | Норма | В консоли |
|---|---|---|---|---|
| `1` | `VIN_SW` (U9) | TP10, D4 | ≈ VIN | `nDUT_FAULT` = 1 |
| `2` | `5V_SW` (U16) | TP18, D10 | 5V | `nDUT_FAULT` = 0, пока `VIN_EN` = 0 (U9 держит линию) |
| `3` | `3V3_SW` (U12) | TP11, D5, Qwiic J12 | 3.3V | `3V3_SW` ≈ 3.3V |
| `4` | `VBUS` J_B (Q1 → U14 ch2) | J15 pin 29 | 5V, повторное `4` — 0V (с 10k на GND; без нагрузки ≈ 5V от утечки MIC2026) | `nUSB_J_B_FAULT` = 1 |
| `5` | GPIO5 = 3.3V вместо Hi-Z | J15 pin 29, с 10k на GND | 0V. Если нет — Q1 при 3.3V приоткрыт, выключать только через Hi-Z | |

Ток всей платы растёт в `IMON`, но `VIN_SW` и `5V_SW` ADS1015 не видит, их мерить мультиметром. Аварию (нагрузка выше лимита, `nDUT_FAULT` = 0) — отдельным тестом.

До старта прошивки (сброс, BOOTSEL, перезагрузка по watchdog) GPIO5 стоит с подтяжкой вниз, и `VBUS` J_B может включиться сам. Проверить: SW1 зажата — J15 pin 29.

### Чип и флеш

- `i`: `CHIP_ID`, степпинг (A2/A3/A4), корпус, JEDEC ID и unique ID флеша, размер прошивки. Норма: QFN-80, JEDEC `ef 40 15` (W25Q16JV, 2048 KB).
- `i` заодно проверяет RP2350-E9 на неподключённом GPIO14: пин подтягивается вверх, потом вниз. На A2 он залипает около 2.2V и читается как 1 — E9 есть. На A3/A4 читается 0.
- `f`: стирает последний сектор 4KB флеша, пишет тестовый шаблон, сверяет, стирает снова. Прошивку не трогает. Норма: `program + verify OK`, стирание десятки ms.

### NVM STUSB4500

`n` читает NVM (5 секторов по 8 байт) и расшифровывает SNK_PDO1–3. Только чтение, в NVM ничего не пишется. Регистры и последовательность доступа в datasheet не описаны, они взяты из `usb-c/STUSB4500`, `NVM_Flasher/Src/NVM/USBPD_CUST_NVM_API.c`. Значения по умолчанию и таблица токов (код 11 = 3.00A) — datasheet, Table 16 и 17.
```
nvm sector 0: 00 00 b0 aa 00 45 00 00
...
nvm: SNK_PDO count 3 | SNK_PDO1 5.00V 1.50A | SNK_PDO2 15.00V 1.50A | SNK_PDO3 20.00V 1.00A
```
Сверить с `stusb4500:` в отчёте `s`: после включения STUSB4500 загружает PDO из NVM, они должны совпасть. Вывод сохранить как бэкап до любой записи.

`w` меняет в NVM только ток SNK_PDO3: 1.0A → 3.0A (sector 3, байт 5: `35` → `b5`). Бэкап платы A (`bringup-notes.md`) зашит в прошивку.
- Если NVM не совпадает с бэкапом байт в байт, ничего не пишет. Если в NVM уже 3.0A, тоже ничего не пишет.
- Спрашивает подтверждение: `Y` (заглавная) — записать, любая другая клавиша или 15s — отмена.
- Стирает и перезаписывает все 5 секторов, читает обратно и сверяет.
- После `nvm write OK` штатно выключить CM5, переткнуть зарядник, в `s` должно быть `SNK_PDO3 20.00V 3.00A`.
- При `FAILED` питание не снимать и повторить `w`: после неудачной попытки сверка с бэкапом до перезагрузки МК отключена.

### Сброс хаба

`r` держит `nHUB_RESET` (GPIO3) в 0 100ms и отпускает в Hi-Z, единицу даёт R88 10k к 3V3 CM5. Выход в 1 не включается никогда.

1. На CM5 во втором терминале: `dmesg -w`.
2. В консоли `r`.
3. Норма: в `dmesg` отключение хаба 0424:2514 и всех устройств на J5, J4, J9, через секунду — подключение заново. Консоль RP2354 не пропадает: её USB идёт на CM5 напрямую, не через хаб. В консоли `line reads 1`.

Флешки на портах хаба на время теста вынуть.

### PWR_KILL

`k` после подтверждения `Y` ставит GPIO12 = 1 на 3s: Q4 прижимает `EN` eFuse IC1, гаснет всё, кроме always-on домена с RP2354. Потом GPIO12 отпускается, R96 держит его в 0, плата и CM5 поднимаются сами.

1. На CM5 `sync`.
2. В консоли `k`, затем `Y`. Консоль и SSH пропадут.
3. На 3s гаснут D8 и D7, TP16 → 0V. После импульса D12 горит постоянно: RP2354 жив и ждёт CM5.
4. CM5 загружается. Открыть консоль: под подсказкой и в `s` строка `boot: CHIP_RESET ..., then watchdog reboot by firmware, last PWR_KILL: HOST_ALIVE dropped ...ms`. Результат хранится до снятия питания с RP2354. `CHIP_RESET` — последний сброс всего чипа: `POR`/`BOR` — пропадало питание RP2354, `RUN_LOW` — сброс по `nRUN` (кнопка SW1 или CM5 через Q3). Watchdog из SDK сбрасывает только ядра и периферию, `CHIP_RESET` он не меняет, поэтому печатается отдельно (`then watchdog ...`, регистр `REASON` и scratch).

Если `HOST_ALIVE` не упал за 3s, консоль не пропадает и пишет `the veto did not work`.

### Watchdog

`x` после подтверждения `Y` перестаёт кормить watchdog и зависает.
1. Включить рейл, например `3`: TP11 = 3.3V.
2. В консоли `x`, затем `Y`. D12 замирает, через 2s `/dev/ttyACM0` пропадает и появляется снова.
3. TP11 = 0V: после сброса GPIO в Hi-Z, рейлы J_B выключены.
4. Открыть консоль: `boot: CHIP_RESET ..., then watchdog timeout (firmware hung)`. После перезагрузки самой прошивкой (`k`, потеря `HOST_ALIVE`) — `then watchdog reboot by firmware`.

## Gadget через J2

CM5 видна с Mac по отладочному USB-C J2 как составное устройство: сеть (NCM), консоль (ACM) и диск на 16MB (mass storage). Скрипт собирает его через configfs, ничего не устанавливает и живёт до перезагрузки.

Ограничения платы A (`bringup-notes.md`):
- Только full-speed (12Mbit/s), в скрипте `max_speed` = `full-speed`. В авто-режиме Mac бесконечно сбрасывает устройство.
- Кабель USB-A ↔ USB-C или адаптер C→A на стороне Mac. С кабелем C↔C не заработало: R39/R40 (`Rd` на CC J2) не запаяны.

### Один раз: J2 в режим устройства

В `/boot/firmware/config.txt` в секции `[cm5]` заменить `dtoverlay=dwc2,dr_mode=host` на `dtoverlay=dwc2,dr_mode=peripheral`, перезагрузить CM5. Проверка: `ls /sys/class/udc` показывает одно устройство (`1000480000.usb`).

### Скрипт

`~/gadget.sh` на CM5:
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
Повторный запуск без перезагрузки падает на `mkdir`: gadget уже собран.

### Порядок

1. CM5: `sudo bash ~/gadget.sh`.
2. Подключить J2 к Mac.
3. CM5: `cat /sys/class/udc/*/state` — `configured`. Если `not attached` и в `dmesg` по кругу `new device is high-speed` / `full-speed` — в скрипте нет строки `max_speed`.
4. Сеть:
    - CM5: `cat /sys/kernel/config/usb_gadget/pinbot/functions/ncm.usb0/host_addr` — MAC интерфейса на стороне Mac.
    - CM5: `sudo nmcli dev set usb0 managed no; sudo ip addr add 10.55.0.1/24 dev usb0; sudo ip link set usb0 up`.
    - Mac: `ifconfig | grep -B4 '<MAC>'` — имя интерфейса `enX` над строкой `ether`.
    - Mac: `sudo ifconfig enX 10.55.0.2/24`, затем `ssh atarity@10.55.0.1`.
5. Консоль:
    - CM5: `sudo systemctl start serial-getty@ttyGS0`.
    - Mac: `screen /dev/tty.usbmodem* 115200`, приглашение `login:`. Выход: Ctrl+A, затем K.
6. Диск: в Finder появляется `PINBOT`, файлы копируются. Образ лежит в `/tmp` и пропадает при перезагрузке CM5.
    - Прочитать на CM5: сначала извлечь `PINBOT` в Finder (Mac допишет кэш в образ), затем `sudo mount -o loop,ro /tmp/pinbot.img /mnt`, `ls /mnt`, `sudo umount /mnt`.
    - Пока диск отдан Mac, монтировать только `ro`, иначе файловая система испортится. CM5 видит образ на момент монтирования: после новых записей с Mac повторить оба шага.

Отключить gadget — перезагрузить CM5. `dr_mode=peripheral` в `config.txt` можно оставить: по требованиям J2 работает только в режиме устройства.

## Питание портов хаба

`uhubctl` (ставится из apt) на CM5: `sudo uhubctl` — найти хаб `0424:2514` и его адрес `-l`, затем `sudo uhubctl -l <hub> -p N -a off` / `-a on`.
- Порты: `-p 1` — J5, `-p 2` — J4, `-p 3` — J9. `-p 4` (J_B) ничего не выключает: `PRTPWR4` не подключён, `VBUS` J_B ведёт RP2354.
- `-l` указывать только хаба `2514`: корневой хаб CM5 может отключить USB-линк RP2354 (питание RP2354 не трогается).
- После `off` `VBUS` порта падает не до 0V, а примерно до 2.5V и спадает минуты, см. `bringup-notes.md`.
