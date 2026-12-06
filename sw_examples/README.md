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
| `console` | USB-консоль: отчёт по команде (входы супервизора, скан I2C_SYS, ADS1015, STUSB4500), включение рейлов J_B по одному, чип и флеш, сброс хаба | выходы: GPIO3 (0 / Hi-Z), GPIO5 (Hi-Z / 0), 7–9, 11. Входы: GPIO2, 4, 6, 10, 13. I2C0: GPIO0/1 |

## console

D12 горит постоянно — ждёт `HOST_ALIVE`, USB выключен. Мигает — USB включён. Вывод на CM5:
```
picocom /dev/ttyACM0
```
Выход: Ctrl+A, Ctrl+X. Команды: `s` или Enter — отчёт, `h` — подсказка, `0`–`5` — рейлы J_B, `i` и `f` — чип и флеш, `r` — сброс хаба (ниже). Отчёт:
```
--- pinbot console, uptime 42s ---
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

### Сброс хаба

`r` держит `nHUB_RESET` (GPIO3) в 0 100ms и отпускает в Hi-Z, единицу даёт R88 10k к 3V3 CM5. Выход в 1 не включается никогда.

1. На CM5 во втором терминале: `dmesg -w`.
2. В консоли `r`.
3. Норма: в `dmesg` отключение хаба 0424:2514 и всех устройств на J5, J4, J9, через секунду — подключение заново. Консоль RP2354 не пропадает: её USB идёт на CM5 напрямую, не через хаб. В консоли `line reads 1`.

Флешки на портах хаба на время теста вынуть.
