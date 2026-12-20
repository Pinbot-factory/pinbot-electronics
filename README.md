[Pinbot](https://pinbot.cc/) is an open-source platform for quickly building test jigs for electronics QA. The platform is made up of [mechanical fixture](https://github.com/Pinbot-factory/pinbot-mechanical), control electronics (this repo), jig-level software and backend to store all test results.

## Pinbot CM5 carrier
This repo is dedicated for the CM5 version of Pinbot control electronics. It is a carrier board for [Raspberry Pi Compute Module 5](https://www.raspberrypi.com/products/compute-module-5/) with an RP2354 supervisor. The supervisor sequences power, watches the host and switches power rails for the device under test, so the jig stays controllable even when CM5 is down. RP2354 GPIO could also be used for DUT testing, fast measurements and PIO.

**It features:**
- USB-C PD input up to 20V contract with eFuse protection and current monitoring
- Always-on RP2354
    - PD contract check and power control for the whole board
    - Host watchdog thru heartbeat line, CM5 reset
    - Firmware update from CM5 over USB (UF2), SWD header as a fallback
- Switched rails for the device under test with current limits and fault signals:
    - VIN up to 20V
    - 5V
    - 3.3V
- 2x 40-pin daughterboard connectors:
    - J_A: 24 GPIO with ESD protection
    - J_B: 8 ADC channels, switched power rails, USB 2.0 and I2C pins
- Telemetry thru onboard ADS1015: input current, VIN, 5V and 3.3V rails
- USB hub
    - 4 downstream ports (3 USB-A + 1 available as pins on J_B)
    - Per-port power control
    - Per-port fault signals for error and power failures handling
- Standard Raspberry Pi 40-pin GPIO headers with SPI, I2C, UART, etc layouted as 2 separate headers for internal and external usage
- CM5 periphery:
    - Gigabit Ethernet
    - HDMI
    - RTC with battery holder
    - USB-C control port for USB gadget mode and eMMC flashing
    - Fan connector, power button, microSD for CM5 Lite
- Qwiic connector for easy I2C expansion
- Power, reset and BOOTSEL buttons, user leds, test points, ESD protection on external lines and more.

Carrier board is 125x95mm. You can use it as a test engine for a small projects and supply them (as well as connected USB periphery) with 20V, 5V and 3.3V.

![Pinbot CM5 PCBA](assets/pinbot-carrier-cm5.jpg)

The repo includes KiCAD source files, generated gerbers, BOM, and everything to produce it on your own. RP2354 *quick firmware examples and bring-up procedures* are also available and briefly [documented](sw_examples/README.md).

## License
- [GNU GPLv3](https://www.gnu.org/licenses/gpl-3.0.en.html) for **software**: firmware, libraries, generators, tools, examples, etc
- [CERN-OHL-S](https://cern-ohl.web.cern.ch/) for **hardware**: PCB schematic, layout, BOM, gerbers, 3D models, g-codes, etc.
- [CC BY-SA 4.0](https://creativecommons.org/licenses/by-sa/4.0/deed.en) is for docs, pictures, articles, video, assets, etc.

Pinbot projects structure may mix different sources and artifacts — check corresponding dirrectories for `LICENSE` file.

-----------
*This project is sponsored by [NLnet](https://nlnet.nl/) as a part of [NGI Zero Review](https://nlnet.nl/NGI0/review/) program.*
<p align="left">
    <a href="https://nlnet.nl/"><img width="200px" src="assets/nlnet-logo.svg"></a>
</p>
