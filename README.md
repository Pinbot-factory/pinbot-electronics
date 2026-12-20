[Pinbot](https://pinbot.cc/) is an open-source platform for quickly building test jigs for electronics QA. The platform is made up of [mechanical fixture](https://github.com/Pinbot-factory/pinbot-mechanical), control electronics (this repo), jig-level software and backend to store all test results.

This monorepo contains PCBA, BOM and schematic files for 2 variants of Pinbot's control board: basic and advanced. Software/firmware examples included as well.
<br /><br />
<table width="100%">
<tr>
<td width="50%" valign="top">

### Pinbot-carrier-zero
<picture>
    <a href="https://github.com/Pinbot-factory/pinbot-electronics/blob/main/pinbot-carrier-zero">
    <img
    alt="Pinbot-carrier-zero"
    src="https://github.com/Pinbot-factory/pinbot-electronics/raw/main/pinbot-carrier-zero/assets/pinbot-carrier-r02.jpg">
    </a>
</picture>
<br /><br />

[Pinbot-carrier-zero](pinbot-carrier-zero/) is a Raspberry Pi Zero 2 -based board you can interface your Device Under Test (DUT) directly. The board also can be used with regular size RPis thru HAT connector.

</td>
<td width="50%" valign="top">

### Pinbot-carrier-CM5
<br />
<picture>
    <a href="https://github.com/Pinbot-factory/pinbot-electronics/blob/main/pinbot-carrier-cm5">
    <img
    alt="Pinbot-carrier-cm5"
    src="https://github.com/Pinbot-factory/pinbot-electronics/raw/main/pinbot-carrier-cm5/assets/pinbot-carrier-cm5.jpg">
    </a>
</picture>
<br /><br />

[Pinbot-carrier-CM5](pinbot-carrier-cm5/) is a RPi CM5 -based board with wider range of features and RP2354 MCU to interface your DUT with.

</td>
</tr>
</table>

## License
- [GNU GPLv3](https://www.gnu.org/licenses/gpl-3.0.en.html) for **software**: firmware, libraries, generators, tools, examples, etc
- [CERN-OHL-S](https://cern-ohl.web.cern.ch/) for **hardware**: PCB schematic, layout, BOM, gerbers, 3D models, g-codes, etc.
- [CC BY-SA 4.0](https://creativecommons.org/licenses/by-sa/4.0/deed.en) is for docs, pictures, articles, video, assets, etc.

Pinbot projects structure may mix different sources and artifacts — check corresponding dirrectories for `LICENSE` file.

-----------
*This project is sponsored by [NLnet](https://nlnet.nl/) as a part of [NGI Zero Review](https://nlnet.nl/NGI0/review/) program.*
<p align="left">
    <a href="https://nlnet.nl/"><img width="200px" src="pinbot-carrier-zero/assets/nlnet-logo.svg"></a>
</p>