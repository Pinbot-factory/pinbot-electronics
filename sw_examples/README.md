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
| `console` | USB-консоль, только чтение, отчёт по команде: входы супервизора, скан I2C_SYS, ADS1015, STUSB4500 | выход: GPIO11. Входы: GPIO2, 4, 6, 10, 13. I2C0: GPIO0/1 |

## console

D12 горит постоянно — ждёт `HOST_ALIVE`, USB выключен. Мигает — USB включён. Вывод на CM5:
```
picocom /dev/ttyACM0
```
Выход: Ctrl+A, Ctrl+X. Команды: `s` или Enter — отчёт, `h` — подсказка. Отчёт:
```
--- pinbot console, uptime 42s ---
inputs: HOST_ALIVE=1 PG_TPS=1 nDUT_FAULT=0 nUSB_J_B_FAULT=1 nHEARTBEAT=1 edges=0 (since last s)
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
- `edges`: на CM5 `for i in $(seq 20); do pinctrl set 38 op dh; sleep 0.1; pinctrl set 38 op dl; sleep 0.1; done`, затем `s`: около 40 фронтов. Вернуть пин: `pinctrl set 38 ip`.
- `stusb4500`: `id` 0x21 или 0x25. Адреса регистров взяты из публичного драйвера ST, в datasheet их нет. Если `id` другой, остальную строку не принимать на веру.
- Выключить CM5 кнопкой SW2: USB RP2354 пропадает, D12 горит постоянно. После включения CM5 консоль появляется снова.
