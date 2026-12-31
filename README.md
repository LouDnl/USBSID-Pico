![USBSID-Pico](images/pcbv1.5b.jpg)<br>
# [<img src="images/usbsid-logo.png" width="250em">](images/usbsid-logo.png)![LouD](images/loud.png)
USBSID-Pico is a RaspberryPi Pico/PicoW (RP2040) & Pico2/Pico2W (RP2350) based board for interfacing one or two MOS SID chips and/or hardware SID emulators over (WEB)USB with your computer, phone, ASID supporting player or USB midi controller.  


# This is USBSID-Pico! :)
| **“Raster Bar” (8-bit)** | **Van Halen's Jump<br>dual SID in Stereo!** | **Next Level** | **Outerversal<br>dual SID in Stereo!** |
|:-:|:-:|:-:|:-:|
| [<img src="https://img.youtube.com/vi/nh0SxO1y6I0/0.jpg" width=75%>](https://www.youtube.com/watch?v=nh0SxO1y6I0)<br><small><sub>by LukHash</sub></small> | [<img src="https://img.youtube.com/vi/lzvkWlDq2TM/0.jpg" width=75%>](https://www.youtube.com/watch?v=lzvkWlDq2TM)<br><small><sub>by Nordischsound</sub></small> | [<img src="https://img.youtube.com/vi/ER8v2g7TlwA/0.jpg" width=75%>](https://www.youtube.com/watch?v=ER8v2g7TlwA)<br><small><sub>by Performers</sub> | [<img src="https://img.youtube.com/vi/h2ThT3TWZEw/0.jpg" width=75%>](https://www.youtube.com/watch?v=h2ThT3TWZEw)<br><small><sub>by Abyxus</sub></small> |

| **Wonderland XI** | **Wonderland XII** | **Wonderland XIII** | **Wonderland XIV** |
|:-:|:-:|:-:|:-:|
| [<img src="https://img.youtube.com/vi/7hiAkLAqsiI/0.jpg" width=75%>](https://www.youtube.com/watch?v=7hiAkLAqsiI)<br><small><sub>by Censor Design</sub></small> | [<img src="https://img.youtube.com/vi/4gckiwzOW9U/0.jpg" width=75%>](https://www.youtube.com/watch?v=4gckiwzOW9U)<br><small><sub>by Censor Design</sub></small> | [<img src="https://img.youtube.com/vi/q4Fg7V2DYCI/0.jpg" width=75%>](https://www.youtube.com/watch?v=q4Fg7V2DYCI)<br><small><sub>by Censor Design</sub> | [<img src="https://img.youtube.com/vi/RTtmsbH4jC0/0.jpg" width=75%>](https://www.youtube.com/watch?v=RTtmsbH4jC0)<br><small><sub>by Censor Design</sub></small> |


# USBSID-Pro (Soon™)
In development is a modular USBSID-Pro featuring 4 SID sockets with 4 mono out ports, switchable audio channels into a single stereo out jack , Midi port, an onboard rp2350b and more. No release date has been planned yet!


# Index
* [This is USBSID-Pico! :)](#this-is-usbsid-pico-)
* [Swag!](#swag)
* [Software support & Features](#software-support-and-features)
  * [USBSID-Configtool](#usbsid-configtool)
  * [Software manual](doc/USBSID-Pico-software-manual.adoc) [PDF](doc/USBSID-Pico-software-manual.pdf)
  * [SID files](#sid-files)
    - [Webbased SID players](#webbased-sid-players)
    - [SID players](#sid-players)
    - [Amiga SID players](#amiga-sid-players)
  * [Commodore 64 emulators](#commodore-64-emulators)
  * [Chiptune trackers using SID's](#chiptune-trackers-using-sids)
  * [Driver code](#driver-code)
  * [Midi](#midi)
  * [Cynthcart VST](#cynthcart-vst)
* [Questions & Support](#questions-and-support)
* [Known issues](#known-issues)
* [Project status](#project-status)
  * [Code status](#code-status)
  * [Supported platforms](#supported-platforms)
  * [Linux Udev rules](#linux-udev-rules)
  * [Windows driver](#windows-driver)
* [Firmware](#firmware)
  * [Configuring your board's firmware](#configuring-your-boards-firmware)
    * [Testing your board](#testing-your-board)
  * [Firmware features](#firmware-features)
    * [Embedded C64 Midi applications (Cynthcart & SID SYNTH)](doc/USBSID-Pico-Embedded-C64-Midi-Applications-manual.adoc) [(PDF)](doc/USBSID-Pico-Embedded-C64-Midi-Applications-manual.pdf)
    * [Embedded USBSID-Player](doc/USBSID-Player-manual.adoc) [(PDF)](doc/USBSID-Player-manual.pdf)
  * [Firmware types and naming](doc/USBSID-Pico-firmware-manual.adoc) [(PDF)](doc/USBSID-Pico-firmware-manual.pdf)
  * [How to flash new firmware](doc/USBSID-Pico-firmware-manual.adoc) [(PDF)](doc/USBSID-Pico-firmware-manual.pdf)
  * [How to configure your board](doc/USBSID-Pico-firmware-manual.adoc) [(PDF)](doc/USBSID-Pico-firmware-manual.pdf)
  * [Building](#building)
* [Hardware](#hardware)
  * [Volume board](#volume-board)
  * [Where to buy](#where-to-buy)
  * [PCB usage information](#pcb-usage-information)
    * [PCB revision v1.0 manual](#pcb-revision-v10-manual)
    * [PCB revision v1.3 manual](#pcb-revision-v13-manual)
  * [Cases](#cases)
  * [PCB Features](#pcb-features)
  * [Open source design files, schematic and BOM](#open-source-design-files-schematic-and-bom)
  * [PCB Development](#pcb-development)
* [Examples](#examples)
* [Acknowledgements](#acknowledgements)
* [Disclaimer](#disclaimer)
* [License](#license)
* [Certification](#certification)


# Swag!
Do you like swag!? Yes please!! [greyandslate](https://bsky.app/profile/greyandslate.bsky.social) created these great t-shirt designs which are available for purchase in his [Smallrun shop](https://smallrun.net/shop/grey-and-slate-haberdashers), link below.  
**Use coupon code USBSID15 for a 15% discount!**  
<p align="center">
  <img src="images/tees/usbsid-pico-tshirt-sids_logo.jpg" width="350" alt="USBSID-Pico t-shirt">
  <img src="images/tees/usbsid-pico-tshirt-board_logo.jpg" width="350" alt="USBSID-Pico t-shirt">
  <br>
  <img src="images/tees/usbsid-pico-tshirt-logo.jpg" width="350" alt="USBSID-Pico t-shirt">
  <img src="images/tees/usbsid-pico-tshirt-board.jpg" width="350" alt="USBSID-Pico t-shirt">
</p>


# Software support and features
![USBSID-Pico](images/pcbv1.3.jpg)  
See the [Software manual](doc/USBSID-Pico-software-manual.adoc) for more information on how to use supported software!  

## USBSID-Configtool
The [USBSID-Configtool](https://github.com/LouDnl/USBSID-Configtool) is a _must have_ tool to configure your board!  
Checkout the [Configtool manual](doc/USBSID-Configtool-manual.adoc) or [PDF](doc/USBSID-Configtool-manual.pdf)  
[<img src="images/screenshot-linux.png" width="500em">](https://github.com/LouDnl/USBSID-Configtool)  

## SID files
USBSID-Pico supports various ways of playing SID files.

#### Webbased SID players
_Chrome: WebUSB, WebSerial and ASID_  
_FIreFox: WebSerial and ASID_  
Out-of-the box playing is supported on these website:  
* [Deepsid by Chordian](https://deepsid.chordian.net)  
  - Select `USBSID-Player` as player in the pulldown menu with `WebUSB (USBSID-Pico)`, `Web Serial (USBSID-Pico)`, `ASID (MIDI)` or `SendSID (onboard player)` as its mode.
  - Select `ASID (MIDI)` as player in the pulldown menu for legacy ASID support.
* [C64jukebox by Kenchis](https://haendel.ddns.net:8443/static/c64jukebox.vue)  
  - Make sure your enable `USB` on the USB page under the Configuration tab.
* [USBSID-Pico SID player](https://usbsid.nl/)  
  - Any of the modes except `RESIDFP` will allow you to play tunes on your board.

#### SID players
| Acid64 Pro | VSID(Vice) | (lib)sidplayfp | Phosphor | sidplay5 (macos) |  
|:-:|:-:|:-:|:-:|:-:|  
| [<img src="images/acid64.png" width="100em">](https://acid64.com/) | [<img src="images/vice.svg" width="100em">](https://sourceforge.net/projects/vice-emu/) | [<img src="images/libsidplayfp.png" width="100em">](https://github.com/libsidplayfp/) | [<img src="images/phosphor.png" width="100em">](https://github.com/sandlbn/Phosphor) | no logo |  
| version [4.4.0+](https://acid64.com/download)<br>(Windows only) | version [3.10.0+](https://github.com/VICE-Team/svn-mirror/releases) | player [2.16+](https://github.com/libsidplayfp/sidplayfp/releases)<br>lib [2.16+](https://github.com/libsidplayfp/libsidplayfp/releases) | [any version](https://github.com/sandlbn/Phosphor/releases) | version [5.1.0+](https://github.com/Alexco500/sidplay5/releases) |  
| up to 3 SIDs | up to 3 SIDs | multiboard | up to 4 SIDs | up to 4 SIDs |  

Other:  
- [SidBerry](https://github.com/LouDnl/SidBerry_usbsid) is a command line SID file player for Linux & Windows with up to 4 SIDs supported (Windows version is buggy).  
- My unofficial fork of [ultraSID](https://github.com/LouDnl/ultraSID_usbsid) has optional hardware output (build option).  
- [TrueSID](https://csdb.dk/release/?id=259243) TrueSID is a Python based graphical SID player which utilizes JSIDPlay2 and / or SidplayFp to play SID tunes  

#### Amiga SID players
Real SID's on the Amiga? Why yes!  
- [erique](https://github.com/erique) and [koobo](https://github.com/koobo) have added support to [playsid](https://github.com/erique/playsid.library)  

## Commodore 64 emulators
Official support has been added to:  
| Vice | JSIDPlay2 | Denise |
|:-:|:-:|:-:|  
| [<img src="images/vice.svg" width="100em">](https://sourceforge.net/projects/vice-emu/) | [<img src="images/jsidplay2.png" width="100em">](https://haendel.ddns.net/~ken/#_latest_beta_versions) | [<img src="images/denise.png" width="100em">](https://sourceforge.net/projects/deniseemu/) |  
| version [3.10.0+](https://github.com/VICE-Team/svn-mirror/releases) | version [4.13+](https://sourceforge.net/projects/jsidplay2/files/jsidplay2/) | version [2.7+](https://github.com/piciji/denise/releases) |  
| multiboard in x64sc (r46516+) | up to 4 SIDs | up to 4 SIDs |  

Others:
- The [devel](https://github.com/slajerek/RetroDebugger/tree/devel) branch of [RetroDebugger](https://github.com/slajerek/RetroDebugger) has official support, up to 4 SIDs are supported. 
- My fork of [RetroDebugger](https://github.com/LouDnl/RetroDebugger_usbsid) also has support, up to 4 SIDs are supported.

## Chiptune trackers using SID's
Into creating chiptunes? USBSID-Pico is your board!
- [sidfactory2](https://github.com/Chordian/sidfactory2) has native USB and ASID support.  
- When using Vice or RetroDebugger you can freely use applications like [SID-Wizard](https://sourceforge.net/projects/sid-wizard/) for music creation.  
- There is also work being done in my forks (Ask on Discord for latest binaries):
  - [loadtracker](https://github.com/LouDnl/loadtracker_usbsid)
  - [GTUltra](https://github.com/LouDnl/GTUltra_usbsid)
  - [Goattracker2](https://github.com/LouDnl/goattracker2_usbsid)
  - [C64GrooveGoat](https://github.com/LouDnl/C64GrooveGoat_usbsid)
  - [SIDwire](https://github.com/LouDnl/sidwire_usbsid)

## Driver code
Want to create your own implementation? You can by using the driver code examples below
- [USBSID-Pico driver](https://github.com/LouDnl/USBSID-Pico-driver) repo is available @ https://github.com/LouDnl/USBSID-Pico-driver and contains `C++`, `Java` and `Javascript` implementation examples
  - [@sandlbn](https://github.com/sandlbn) has created a driver in `Rust` which is available as [USBSID-Pico-Rust-driver](https://github.com/sandlbn/USBSID-Pico-Rust-driver)
- [HardSID USB / SidBlaster USB](examples/hardsid-sidblaster) emulation driver example

## Midi
USBSID-Pico acts as Midi device and supports basic Midi in ~ note that Midi is still in development and in Beta phase.  
This means that no support is available here at this time, please visit the Discord for more information.

## Cynthcart VST
Raros has made a custom VST (Windows only) to use with the Cynthcart embedded firmware version.  
Checkout the [README.md](examples/Cynthcart-Ninja_VST/README.md) he made for more information!


# Questions and Support
Any questions about or support with USBSID-Pico can be asked 
* [Discord](https://discord.gg/zG2rxXuT2g)
* [Github discussions](https://github.com/LouDnl/USBSID-Pico/discussions)
* [USBSID manuals](doc/)


# Known issues
**PCB/Audio/etc**
* Possible audible low/high alternating hum when using a Pico1 or Pico2 board that has an RGB LED onboard.  
  - __Cause:__ Ground loop, when two or more interconnected pieces of audio equipment are plugged into different power outlets (with or without ground pins), creating multiple paths to the electrical ground.  
  - __Example:__ When powering the board from your computer and routing the audio out back into your computer.  
  - __Example:__ When powering the board from your computer and routing the audio out into speakers but both connected to different outlets.  
  - __Fix:__ Route the audio out through a ground loop isolator.  
  - __Fix:__ Connect audio out to headphones.  
  - __Note:__ Its more present on v1.0 and v1.3 board, but still there on v1.5 boards. To fix this on the board would require significant layout and pcb changes.  

**Firmware/Software**
* Switching on readmode and then switching it off again without restarting the PCB and Vice _can_ result in distorted audio  
* Highly demanding cycle-exact SID tunes (e.g. some digi/sample tunes) may not play at full speed on Pico1 or Pico1_w (RP2040) boards. Pico2 or Pico2_w (RP2350) is recommended for these tunes.  
* Crackles, clicks or short dropouts with highly demanding, cycle-exact SID tunes when the board is connected through a USB hub or a long/poor cable.  
  - __Cause:__ These tunes send thousands of small USB packets per second and the board only buffers a few writes. Hub type and speed, cable quality and other devices on the connection add delay.  
  - __Fix:__ Connect the board directly to a USB port of your computer.  
  - __Fix:__ When a hub is needed, use a powered USB 2.0 (480 Mbit/s) or newer hub, preferably multi-TT, no chained hubs, and a short, good quality data cable.  
  - __Note:__ See [USB connection: hubs and cables](doc/USBSID-Pico-software-manual.adoc#usb-connection) in the software manual.  


# Project status
Visit the [Project Page](https://github.com/users/LouDnl/projects/1) for an up-to-date list of things being worked on.
While in development any mentioned features, options, etc. are subject to change.  

### Code status
|          | Master             | Dev                    |
| -------  | :-----             | :-----                 |
| Release  | [![release][1]][A] | [![tag][2]][B]       |
| Build    | [![build][3]][C]   | [![build][4]][C]       |
| Commit   | [![commit][5]][D]  | [![commit][6]][E]      |
|          | **Other**          |
| Latest   | [![tag][7]][F]     | [![release][8]][G]     |
| Open     | [![issues][9]][H]  | [![discussions][10]][I] |
| Info     | [![license][11]][J] | [![language][12]][K]   |

[1]: https://img.shields.io/github/v/release/LouDnl/USBSID-Pico
[2]: https://img.shields.io/github/v/tag/LouDnl/USBSID-Pico
[3]: https://img.shields.io/github/actions/workflow/status/LouDnl/USBSID-Pico/build.yml?branch=master
[4]: https://img.shields.io/github/actions/workflow/status/LouDnl/USBSID-Pico/build.yml?branch=dev
[5]: https://shields.io/github/last-commit/LouDnl/USBSID-Pico/master
[6]: https://shields.io/github/last-commit/LouDnl/USBSID-Pico/dev
[7]: https://shields.io/github/v/tag/LouDnl/USBSID-Pico?sort=semver
[8]: https://shields.io/github/v/release/LouDnl/USBSID-Pico
[9]: https://shields.io/github/issues/LouDnl/USBSID-Pico
[10]: https://shields.io/github/discussions/LouDnl/USBSID-Pico
[11]: https://shields.io/github/license/LouDnl/USBSID-Pico
[12]: https://shields.io/github/languages/top/LouDnl/USBSID-Pico
[A]: https://github.com/LouDnl/USBSID-Pico/actions/workflows/release.yml
[B]: https://github.com/LouDnl/USBSID-Pico/actions/workflows/tagged_build.yml
[C]: https://github.com/LouDnl/USBSID-Pico/actions/workflows/build.yml
[D]: https://github.com/LouDnl/USBSID-Pico/commits/master/
[E]: https://github.com/LouDnl/USBSID-Pico/commits/dev/
[F]: https://github.com/LouDnl/USBSID-Pico/tags
[G]: https://github.com/LouDnl/USBSID-Pico/releases
[H]: https://github.com/LouDnl/USBSID-Pico/issues
[I]: https://github.com/LouDnl/USBSID-Pico/discussions
[J]: https://github.com/LouDnl/USBSID-Pico/blob/master/LICENSE
[K]: https://github.com/LouDnl/USBSID-Pico

### Supported platforms
See the [Software manual](doc/USBSID-Pico-software-manual.adoc) for driver installation and supported software information!  
_In development_  
Linux: Vice, JSidplay2, Denise, SidplayFp, RetroDebugger, SidBerry, USB Midi, WebUSB & ASID (in webbrowser) SID Play  
Windows: Vice, JSidplay2, Denise, SidBerry, USB Midi, WebUSB & ASID (in webbrowser) SID Play  
Android: USB Midi, WebUSB & ASID (in webbrowser) SID Play
Amiga: PlaySID library

#### Linux Udev rules
See the [Software manual](doc/USBSID-Pico-software-manual.adoc) for udev rule installation information!  
An example rule file can be found [here](examples/udev-rules/69-usbsid-permissions.rules).

#### Windows driver
See the [Software manual](doc/USBSID-Pico-software-manual.adoc) for driver installation information!


# Firmware
See the [releases page](https://github.com/LouDnl/USBSID-Pico/releases) for more information on what's changed and previous releases.  

**WARNING!** Whenever the embedded USBSID-Player, Cynthcart or SID SYNTH is used the Pico MCU is overclocked to 250MHz (rp2040 & rp2350). Passive cooling _might/could_ be needed.  

### Configuring your board's firmware
Use the new official [USBSID-Configtool](https://github.com/LouDnl/USBSID-Configtool) to configure your board.  
Downloads are available in the [releases](https://github.com/LouDnl/USBSID-Configtool/releases) section of the tools githubpage.  
Make sure you read the [Firmware manual](doc/USBSID-Pico-firmware-manual.adoc) for more information on how to set up your board!  

#### Testing your board
You can test your board with WebUSB and ASID on the same site as its web configuration tool: [USBSID web configuration tool](https://usbsid.nl/) (requires a Chrome based browser, Firefox 151 and up works with Web Serial).  
It opens on its `Player` tab in software playback mode, select a board `Mode` before connecting.  

### Firmware features
The firmware is still in development so features might change, be added or removed.
- By default both sockets are enabled and the configuration is set to 2 SID's.
- Custom CDC protocol for playing SID files or usage with emulators
  - Cycled write delay value N takes N + 1 PHI2 cycles: USB hosts send write spacing minus 1. NSD clients send spacing unchanged, firmware subtracts
- WebUSB support using the same CDC protocol for WebUSB supporting players
  - Play SID files in your browser via [Deepsid](https://deepsid.chordian.net/) by Chordian
  - Play SID files in your browser via [C64jukebox](https://haendel.ddns.net:8443/static/c64jukebox.vue) by Kenchis
- Dedicated WebSerial CDC interface for Windows, where WebUSB can crash the browser
- Midi (in) ASID support (heavily inspired by multiple sources)
  - Play SID files in your (midi supporting) browser via [Deepsid](https://deepsid.chordian.net/) by Chordian
  - Play SID files in your (midi supporting) browser via [IneSID](https://inesid.fazibear.me/) by Fazibear
- Midi device support over USB
  - Use your USBSID-Pico as Synth with your Midi controller
- Cynthcart and SID SYNTH embedded (special firmwares only)
  - Starting with firmware version v0.6.0-BETA and up some firmwares have Cynthcart as midi input, SID SYNTH by LukHash is added as second application  
    See the [USBSID-Pico Embedded C64 Midi Applications manual](doc/USBSID-Pico-Embedded-C64-Midi-Applications-manual.pdf) for more information!
- Embedded USBSID-Player for playing PSID, RSID, PRG or P00 files without a computer operated emulator!
  - Starting with firmware version v0.6.0-BETA and up some firmwares have USBSID-Player embedded  
    See the [USBSID-Player manual](doc/USBSID-Player-manual.pdf) for more information!
- Two SID sockets with up to 4 SID's (e.g. SKPico) supported
  - Socket one address range $00 ~ $7F (default $00 ~ $1F) auto based on configuration settings
  - Socket two address range $00 ~ $7F (default $40 ~ $7F) auto based on configuration settings
  - Configurable via [config-tool](examples/config-tool) for Linux and Windows
- Onboard LED acts as VU meter calculated by the voices of SID1 (Pico & Pico2 only)
- Onboard RGB LED acts as second VU meter calculated by the voices of SID1 (default)
  - Requires Black Pico clone board with RGB LED onboard!
  - SID voices to use for calculation can be changed in config
- Uses the [TinyUSB](https://github.com/hathach/tinyusb) stack
- Network SID Device (NSD) server over WiFi (`pico_w`/`pico2_w`)
  - Appears on the LAN and is auto-discovered by NSD clients such as ACID 64, JSidplay2 and SIDPlay
  - Configuration of SSID/PSK WIFI/Bluetooth enable via configtool
  - Plays cycle-exact SID streams on real hardware, USB stays fully functional
  - Bluetooth Classic SPP transport for the same protocol via a host-side bridge ([`examples/nsd_spp_bridge.py`](examples/nsd_spp_bridge.py)) for clients that only speak TCP
  - Speaks protocol version 5 (up to 16 SIDs and FM OPL), routed to the FM OPL socket when configured. `TRY_WRITE_EX` address `$DF40` is the FM OPL address port and `$DF50` the data port
  - Lets a v5 client enable or disable FM OPL on a SID socket remotely (same as the config tool), enabling a disabled FM OPL resets the chip
  - NSD enable and discovery settings apply live, WiFi state and IP address can be queried (`cfg_usbsid -wifis`)
- Network SID Device (NSD) server over USB network (`pico2`, separate `_usbnet` firmwares)
  - Adds a USB network interface (CDC-NCM) to the board, no WiFi needed
  - Off by default, switch it on with `cfg_usbsid -unen 1`, the board saves and reboots on change
- Optional SID register stream on a second vendor USB interface (build with `-DENABLE_SID_STREAM=1`), plus batch reads of up to 63 registers per USB packet
- USB RX ringbuffer (default on): up to 8 incoming USB packets are buffered and played from the main loop: a host USB scheduling delay no longer leaves the SID idle (no cracks on write-heavy tunes). Applies to CDC and WebUSB, rp2040 and rp2350, takes effect after a reboot
- Clock link (default off): mirror the SID clock to PHI2 for linking boards, or drive PHI1 from an external clock on PHI2; set with `cfg_usbsid -lclk` or the Configtool, the board saves and reboots on change
#### v1.3+ PCB
- Audio switch Stereo/Mono control
#### v1.5+ PCB
- Socket voltage control

### Building
You can build this firmware using Pico SDK 2.2.0 and its included TinyUSB. Be sure to clone the SDK with `--recurse-submodules`.  
After download run `cd pico-sdk/lib/tinyusb` and then `python3 tools/get_deps.py PICO_PLATFORM` where PICO_PLATFORM is either rp2040 or rp2350 depending on the board you are using.


# Hardware

## Where to buy
#### My SmallRun store
You can purchase/pre-order (semi) assembled boards with or without Pico via my [SmallRun store](https://smallrun.net/shop/loud)!  
[<img src="images/smallrun-35.png" width="150em">](https://smallrun.net/shop/loud)  
<!-- Sponsored by [<img src="images/pcbway.png" width="150em">](images/pcbway.png) -->
#### PCBWay
At a minimum of 5 bare or assembled boards it is also possible to purchase PCB's at PCBWay  
No account yet at [PCBWay](https://pcbway.com/g/2458i7)? Please use [my referral link](https://pcbway.com/g/2458i7) to register, thanks!  
[Volume daughterboard](https://www.pcbway.com/project/shareproject/USBSID_Pico_Volume_daughterboard_5b782004.html)  
[PCB revision v1.5 (soon!)](#)  
[PCB revision v1.3](https://www.pcbway.com/project/shareproject/USBSID_Pico_v1_3_05f2b88e.html)  
[PCB revision v1.0](https://www.pcbway.com/project/shareproject/USBSID_Pico_c99c9748.html)  
#### Known and approved resellers
[Run Stop Re-Store](https://www.runstoprestore.nl) at [Retro8BITshop](https://www.retro8bitshop.com) is the first reseller to sell licensed USBSID-Pico boards.  
PCB revision v1.3 [product page](https://www.retro8bitshop.com/product/usbsid-pico-by-loud/)

## PCB usage information
Your USBSID-Pico PCB has several hardware features like jumpers and pins that require your attention. Click on the viewing method
### PCB revision v1.5 manual
- [Open online PCB v1.5 manual](doc/USBSID-Pico-PCBv1.5-manual.adoc)
- [Download PCB v1.5 PDF manual](doc/USBSID-Pico-PCBv1.5-manual.pdf)
### PCB revision v1.3 manual
- [Open online PCB v1.3 manual](doc/USBSID-Pico-PCBv1.3-manual.adoc)
- [Download PCB v1.3 PDF manual](doc/USBSID-Pico-PCBv1.3-manual.pdf)
### PCB revision v1.0 manual
- [Open online PCB v1.0 manual](doc/USBSID-Pico-PCBv1.0-manual.adoc)
- [Download PCB v1.0 PDF manual](doc/USBSID-Pico-PCBv1.0-manual.pdf)
### Volume board
An optional volume board to control left and right audio independently.  
- Plug and play compatible with v1.5+ boards.  
- Compatibale with v1.3 boards with a small modification to provide voltage.  
Checkout the [manual](doc/USBSID-Volume-daughterboard.adoc) or [PDF](doc/USBSID-Volume-daughterboard.pdf)  
![USBSID-Pico](images/volume_daughterboard_seated.jpg)  
![USBSID-Pico](images/volume_daughterboard_bottom.jpg)  
_Yes! There are cats ;-)_  

## Cases
All USBSID-Pico community created cases are available in the [cases](cases/) directory, direct links below.  
_Cases for PCB revision v1.0:_
* [Cartridge case](cases/v1.0/spotUP) by [@spotUP](https://github.com/spotUP/)
* [boxy case](cases/v1.0/schorsch3000) by [@schorsch3000](https://github.com/schorsch3000/)

_Cases for PCB revision v1.3:_
* [spotUP Cartridge case revisited](cases/v1.3/spotUP-revisited) by [@LouD](https://github.com/LouDnl/)
* [Dual USBSID-Pico Commodore 64 Case](cases/v1.3/Dual_USBSID-Pico_Commodore_64_Case) by [@OlefinMakes](https://github.com/OlefinMakes/)

_Cases for PCB revision v1.5:_  
* [spotUp Cartridge case, LouD v1.5 remix](cases/v1.5/spotUp-LouD_remix) by [@LouD](https://github.com/LouDnl/)

## PCB Features
### volume board
- Control the volume of the left and right audio channel independently
### revision v1.5
- Improved voltage and audio filtering
  - Input voltage filtering with π LC filter
  - ESD protection diode on audio port for (minimal) backwards/reverse voltage protection
  - Extra filter capacitors on SID 5v and hv (9v/12v) voltage input
  - Softpull to gnd when headphone jack is empty (should help against clicks on jack insert)
- Jumperless design
  - Automatic 9v/12v selection based on detected Chip/SID
    - sockets are independently configuratble for 9v or 12
    - 5v and hv (9v/12v) on/off is for both sockets (sorry not enough gpios!)
  - Automatic per socket SID filter capacitor selection based on detected Chip/SID
  - Automatic per socket 6581 shunt resistor on/off based on detected Chip/SID
  - Automatic per socket 8580 digiboost based on detected Chip/SID
- Updated audio expansion pins
  - Plug and play ready for the new "Volume daughterboard"
  - Ext IN always connected 
    - Be carefull when connecting anything to this pin!
  - Includes SID voltage pin
- Includes all other features from v1.3
### revision v1.3
- Supports all MOS SID chips e.g. MOS6581, MOS6582 & MOS8580
- Supports SID chip replacements e.g. [SIDKick-Pico](https://github.com/frntc/SIDKick-pico), [ARMSID](https://www.nobomi.cz/8bit/armsid/index_en.php) & [FPGASID](https://www.fpgasid.de), [SwinSID](https://github.com/dmantione/swinsid).
- USBSID-Pico will by default generate a 1 MHz square wave using pio
  - other clock speeds are configurable
- IO controlled Stereo/Mono switch, can be set in config or toggled during play with supported players
  - SID1 audio left
  - SID2 audio right
- Powered via USB
  - Three separate voltage regulators for filtered voltages to the SIDS
  - 1x fixed 5 volts and 2x 9 volts or 12 volts
  - 5v stepup for clean 5v VCC to both SID chips
  - Supports mixed voltage! e.g. you can use one MOS6581 (12v) together with one MOS6582 (9v) or MOS8580 (9v)
  - 12v/9v jumper for each SID socket, defautls to 12v ~ inspired by SIDBlaster-Nano design
- Audio out filter as in the C64 schematics
  - With optional 6581 resistor, solder the 6581 jumper pad in each audio circuit for this.
- Optional EXT-IN pulldown resistor as filter bypass to reduce filter noise for Digiplay on 8580 SID's
- SID socket placement is more spread out for:
  - easier filter capacitor access
  - optional ZIF sockets
- Better IO port layout
  - Unused GPIO pins for optional future expansion boards
  - IO5 pins for quad SID configuration
  - Uart pins
  - SID Ext in pins (requires closing the solder jumper on the bottom)
  - Ground pin
- New soldermask art ;)
### revision v1.0
- Supports all MOS SID chips e.g. MOS6581, MOS6582 & MOS8580
- Supports SID chip replacements e.g. [SIDKick-Pico](https://github.com/frntc/SIDKick-pico), [SwinSID](https://github.com/dmantione/swinsid), ARMSID (untested), FPGASID (untested)
- 1 MHz oscillator (external optional, enabled via jumper pad)
  - if no external clock is detected USBSID-Pico will generate a 1 MHz square wave using pio
    - clock speed is configurable
  - if an external clock is detected will read the external clock signal
- Power via USB
  - 5v stepup for clean 5v VCC to both SID chips
  - 12v or 9v stepup for clean VDD to both SID chips
    - 12v/9v jumper, defautls to 12v ~ inspired by [SIDBlaster-Nano](https://codeberg.org/CBMretro/SIDBlaster-USB_Nano) design
- Audio out filter as in the [C64 schematics](https://www.zimmers.net/anonftp/pub/cbm/schematics/computers/c64/250469-rev.A-right.gif)
  - With optional 6581 resistor, solder the 6581 (mislabeled 8580!) jumper pad in each audio circuit for this.
- Audio jumper
  - SID1 audio left & right
  - SID1 audio left & SID2 audio right
- Optional EXT-IN pulldown resistor as filter bypass to reduce filter noise for Digiplay on 8580 SID's

## Open source design files, schematic and BOM
If you want and are up to it you can solder your own PCB or create your own development board using  
the open source KiCad design files and gerbers documents below.
#### revision v1.0
- [USBSID-Pico v1.0 schematic](hardware/v1.0-schematic.pdf)
- [USBSID-Pico v1.0 interactive BOM](https://htmlpreview.github.io/?https://github.com/LouDnl/USBSID-Pico/blob/master/hardware/v1.0-ibom.html)
- [USBSID-Pico v1.0 KiCad project & gerber files](hardware/USBSID-Pico-v1.0/README.md)
#### revision v1.3
- [USBSID-Pico v1.3 schematic](hardware/v1.3-schematic.pdf)
- [USBSID-Pico v1.3 interactive BOM](https://htmlpreview.github.io/?https://github.com/LouDnl/USBSID-Pico/blob/master/hardware/v1.3-ibom.html)
- [USBSID-Pico v1.3 KiCad project & gerber files](hardware/USBSID-Pico-v1.3/README.md) 
#### revision v1.5c
- [USBSID-Pico v1.5 schematic](hardware/v1.5c-schematic.pdf)
- [USBSID-Pico v1.5 interactive BOM](https://htmlpreview.github.io/?https://github.com/LouDnl/USBSID-Pico/blob/master/hardware/v1.5c-ibom.html)
#### volume-daughterboard v1.0
- [USBSID-Volume-daughterboard schematic](hardware/volume-daughterboard-schematic.pdf)
- [USBSID-Volume-daughterboard interactive BOM](https://htmlpreview.github.io/?https://github.com/LouDnl/USBSID-Pico/blob/master/hardware/volume-daughterboard-ibom.html)
- [USBSID-Volume-daughterboard KiCad project & gerber files](hardware/Volume-daughterboard/README.md) 
#### Datasheets of parts used
[Datasheets](resources/)

## PCB Development
* v1.5c **release** board<br>
  [<img src="images/v1.5c-top.png" width="50%">](images/v1.5c-top.png)  
* v1.5b _unreleased_ board<br>
  [<img src="images/v1.5b-top.png" width="50%">](images/v1.5b-top.png)  
* v1.5 _unreleased_ board<br>
  [<img src="images/v1.5-top.png" width="50%">](images/v1.5-top.png)  
* v1.4d _unreleased_ board<br>
  [<img src="images/v1.4d-top.png" width="50%">](images/v1.4d-top.png)  
* v1.4 _unreleased_ board<br>
  [<img src="images/v1.4-top.png" width="50%">](images/v1.4-top.png)  
* v1.3c _unreleased_ board<br>
  [<img src="images/v1.3c-top.png" width="50%">](images/v1.3c-top.png)  
* v1.3b **release** board<br>
  [<img src="images/v1.3b-top.png" width="50%">](images/v1.3b-top.png)  
* v1.2 _unreleased_ board<br>
  [<img src="images/v1.2-top.png" width="50%">](images/v1.2-top.png)  
* v1.1 _unreleased_, unfinished and skipped
* v1.0 **release** board<br>
  [<img src="images/v1.0-top.png" width="50%">](images/v1.0-top.png)  
* v0.2 _unreleased_ testboard<br>
  [<img src="images/v0.2-top.png" width="50%">](images/v0.2-top.png)  
* v0.1 _unreleased_ testboard<br>
  [<img src="images/v0.1-top.png" width="50%">](images/v0.1-top.png)  


# Examples
Visit my [Youtube channel](https://www.youtube.com/channel/UCOu1hPBTsEbG7ZFnk9-29KQ), [other socials](https://github.com/LouDnl) or the [SHOWCASE](SHOWCASE.md) page to see more examples of the board in action.


# Acknowledgements
Special thanks goes out to [@tobozo](https://github.com/tobozo/) for making the USBSID-Pico logo and for his (mental🤣) support since starting this project.  
Thanks to [@erique](https://github.com/erique) and [@koobo](https://github.com/koobo) for creating and implementing Amiga support!  
Thanks to [@Chordian](https://github.com/Chordian) for implementing my crappy webusb solution into deepsid.  
Thanks to [@kenchis](https://sourceforge.net/u/kenchis/profile/) for adding webusb support to jsidplay2's c64jukebox.  
Thanks to [PiCiJi](https://bitbucket.org/piciji/workspace/overview) for adding support to Denise.  
Thanks to [Paul Slocum](https://github.com/PaulSlocum) for creating Cynthcart and to Mario Ballano for creating emudore.  
Thanks to [LukHash](https://lukhash.bandcamp.com/) for creating SID SYNTH and for allowing it to be embedded in the firmware. Buy the [Neon Airlines](https://lukhash.bandcamp.com/album/neon-airlines) album to get the SID SYNTH bonus disk and manuals!  

Some portions of this code and board are heavily inspired on projects by other great people.
Some of those projects are - in no particular order:
* [SIDKICK-pico by Frenetic](https://github.com/frntc/SIDKick-pico)
* [SIDBlaster USB Nano by CBMretro](https://codeberg.org/CBMretro/SIDBlaster-USB_Nano)
* [TherapSID by Twisted Electrons](https://github.com/twistedelectrons/TherapSID)
* [TeensyROM by Sensorium Embedded](https://github.com/SensoriumEmbedded/TeensyROM)
* [SID Factory II by Chordian](https://github.com/Chordian/sidfactory2)
* [Cynthcart by PaulSlocum](https://github.com/PaulSlocum/cynthcart)
* [SID SYNTH by LukHash](https://lukhash.bandcamp.com/album/neon-airlines)


# Disclaimer
I do this stuff in my free time for my enjoyment. Since I like to share my joy in creating this with everyone I try my best to provide a working PCB and Firmware. I am in no way an electronics engineer and can give __no guarantees__ that this stuff does not break or damage your hardware, computer, phone, or whatever you try to hook it up to. Be sure to take great care when inserting any real MOS SID chips into the board. While everything has been tested with real chips, this is in no way a guarantee that nothing could go wrong. Use of this board and firmware at your own risk! I am in no way responsible for your damaged hardware. That being said, have fun!


# License
### Software License ~ GNUv2
All code written by me in this repository is licensed under the terms of the GNU General Public License as published by the Free Software Foundation, version 2.
Any code in this repository that is not written by me automatically falls under the licensing conditions by the authors of said code as mentioned in the source code header.
For for more information about this license please read the LICENSE document in the root of the USBSID-Pico repository.

### USBSID-Pico v1.5 PCB Hardware License ~ CC BY-NC-ND 4.0
USBSID-Pico v1.5 PCB © 2026 by <a href="https://github.com/LouDnl">LouD</a> is licensed under <a href="https://creativecommons.org/licenses/by-nc-nd/4.0/">Creative Commons Attribution-NonCommercial-NoDerivatives 4.0 International</a><img src="https://mirrors.creativecommons.org/presskit/icons/cc.svg" alt="" width="20em" style="max-width: 1em;max-height:1em;margin-left: .2em;"><img src="https://mirrors.creativecommons.org/presskit/icons/by.svg" alt="" width="20em" style="max-width: 1em;max-height:1em;margin-left: .2em;"><img src="https://mirrors.creativecommons.org/presskit/icons/nc.svg" alt="" width="20em" style="max-width: 1em;max-height:1em;margin-left: .2em;"><img src="https://mirrors.creativecommons.org/presskit/icons/nd.svg" alt="" width="20em" style="max-width: 1em;max-height:1em;margin-left: .2em;">

### USBSID-Pico v1.3 PCB Hardware License ~ CC BY-SA 4.0
<a href="https://github.com/LouDnl/USBSID-Pico/tree/master/hardware/USBSID-Pico-v1.3">USBSID-Pico v1.3 PCB</a> © 2025-2026 by <a href="https://github.com/LouDnl">LouD</a> is licensed under <a href="https://creativecommons.org/licenses/by-sa/4.0/">Creative Commons Attribution-ShareAlike 4.0 International</a><img src="https://mirrors.creativecommons.org/presskit/icons/cc.svg" alt="" width="20em" style="max-width: 1em;max-height:1em;margin-left: .2em;"><img src="https://mirrors.creativecommons.org/presskit/icons/by.svg" alt="" width="20em" style="max-width: 1em;max-height:1em;margin-left: .2em;"><img src="https://mirrors.creativecommons.org/presskit/icons/sa.svg" alt="" width="20em" style="max-width: 1em;max-height:1em;margin-left: .2em;">  

### USBSID-Pico v1.0 PCB Hardware License ~ CC BY-SA 4.0
<a href="https://github.com/LouDnl/USBSID-Pico/tree/master/hardware/USBSID-Pico-v1.0">USBSID-Pico v1.0 PCB</a> © 2024-2026 by <a href="https://github.com/LouDnl">LouD</a> is licensed under <a href="https://creativecommons.org/licenses/by-sa/4.0/">Creative Commons Attribution-ShareAlike 4.0 International</a><img src="https://mirrors.creativecommons.org/presskit/icons/cc.svg" alt="" width="20em" style="max-width: 1em;max-height:1em;margin-left: .2em;"><img src="https://mirrors.creativecommons.org/presskit/icons/by.svg" alt="" width="20em" style="max-width: 1em;max-height:1em;margin-left: .2em;"><img src="https://mirrors.creativecommons.org/presskit/icons/sa.svg" alt="" width="20em" style="max-width: 1em;max-height:1em;margin-left: .2em;">  

### USBSID-Volume-daughterboard PCB Hardware License ~ CC BY-SA 4.0
Volume-daughterboard v1.0 PCB © 2026 by <a href="https://github.com/LouDnl">LouD</a> is licensed under <a href="https://creativecommons.org/licenses/by-sa/4.0/">Creative Commons Attribution-ShareAlike 4.0 International</a><img src="https://mirrors.creativecommons.org/presskit/icons/cc.svg" alt="" width="20em" style="max-width: 1em;max-height:1em;margin-left: .2em;"><img src="https://mirrors.creativecommons.org/presskit/icons/by.svg" alt="" width="20em" style="max-width: 1em;max-height:1em;margin-left: .2em;"><img src="https://mirrors.creativecommons.org/presskit/icons/sa.svg" alt="" width="20em" style="max-width: 1em;max-height:1em;margin-left: .2em;">  

# Certification
### USBSID-Pico v1.3 PCB OSHWA certification
[<img src="hardware/USBSID-Pico-v1.3/logos/certification-mark-NL000045-stacked.png" width="20%">](https://certification.oshwa.org/nl000045.html)  
[OSHW] NL000045 | Certified open source hardware | [oshwa.org/cert](https://certification.oshwa.org/nl000045.html)

### USBSID-Pico v1.0 PCB OSHWA certification
[<img src="hardware/USBSID-Pico-v1.0/logos/certification-mark-NL000035-stacked.png" width="20%">](https://certification.oshwa.org/nl000035.html)  
[OSHW] NL000035 | Certified open source hardware | [oshwa.org/cert](https://certification.oshwa.org/nl000035.html)
