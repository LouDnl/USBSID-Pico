# Changelog
Please refer to the [releases page](https://github.com/LouDnl/USBSID-Pico/releases) for more information on version changes

#### Version: Unreleased
* Add SID SYNTH as second embedded C64 Midi application
  - add SID SYNTH by LukHash as second embedded C64 Midi application next to Cynthcart, selected with the new persisted `Midi.emulator_app` config item (0 Cynthcart, 1 SID SYNTH), the item shares its byte with `Midi.enabled` and older saved configs read 0
  - add the `C64App` enum and `embedded_c64app_str()` in `usbsid_constants`
  - start, stop and restart the selected application with CC 117, 118 and 119 and with the new SysEx `SYSEX_EMULATOR` (0x30, `F0 50 30 <op> [app] F7`), the SysEx command can select the application first and is handled before the Midi enabled setting
  - restart is a real fresh boot of the selected application
  - run the application through the new generic embedded application loader in the USBSID-Player, `usbsid.c` and `sid_player.c` use `start_c64app()` and `run_c64app()`
  - add the config commands `SET_C64_MIDIAPP` (save with byte 3 = 1) plus start, stop and restart to `config.c`
  - add `-sapp`, `-startapp`, `-stopapp`, `-restartapp` and the Midi help page to `cfg_usbsid`
* Add a user remappable MIDI CC map with SysEx control
  - give all 64 CC functions a fixed function id in `midi_defs.h`, one global map for all 16 channels, ids 0-51 remappable and ids 52-63 fixed
  - renumber the default CC map to MIDI 1.0 conform numbers, the embedded application enable, disable and reset CCs move from 85-87 to 117-119
  - build the CC dispatch table from the map and rebind it on every map change, a saved map is bound at boot too
  - refuse a map change that uses a CC number above 119, a number held by another function, a reserved embedded application number, or a changed fixed id, and keep the live map untouched
  - allow unassigning a remappable function with `MIDI_CC_UNASSIGNED`
  - read the handler slot once in `handle_control_change()` to prevent a NULL call when the map changes from the other core
  - add SysEx `SYSEX_MIDI_CCMAP_SET` (0x2C), `SYSEX_MIDI_CCMAP_DUMP` (0x2D) with reply `SYSEX_MIDI_CCMAP_DATA` (0x2E, 53 bytes per page, 4 pages) and `SYSEX_MIDI_CCMAP_RESET` (0x2F, 0 defaults, 1 unassign), changes stay in RAM until `SYSEX_MIDI_SAVE`
  - save the map in the MIDI flash blob, version 4, and migrate a saved version 3 blob with its channels, patches and arp tables intact and the map at its defaults
  - restore the default map on a MIDI reset and the saved map on a MIDI System Reset
  - reduce the stack use of the MIDI config load from 2544 to 144 bytes
  - raise `CFG_TUD_MIDI_TX_BUFSIZE` from 64 to 128 to stop a 53 byte DUMP reply being cut off, which also fixes the truncated patch DUMP reply
  - update the embedded application CC comments in `midi.c` to 117-119
* Add serial MIDI in on a GPIO for RP2350A boards
  - add `src/uart.c` as UART receive core on pio2 SM0 with a 256 byte queue that drops and counts when full, move the SID write protocol into `src/uart/sidwrites.c`
  - add `src/uart/midi_in.c`: packetize 31250 baud DIN MIDI into USB MIDI packets with running status and realtime bytes, feed the existing MIDI parser from `core0_loop()`
  - let one input own a SysEx until `0xF7`, hold the other input meanwhile, reset the parser after 200 ms without a data byte on a UART SysEx and after 500 ms without a USB packet on a USB SysEx that blocks DIN
  - start only when MIDI UART in is on and the MIDI feature is enabled, otherwise nothing is claimed
  - ignore the MIDI UART in and clock link GPIO 17 clash at boot while the MIDI feature is disabled, the clock link stays on
  - share pio2 with the CYW43 on pico2_w network builds, SM0 is claimed first
  - pause DIN receive during every flash save and drop what arrived meanwhile, so a SysEx in progress is released and the parser restarts clean
  - fix `src/uart/sidwrites.c` accepting a packet size above the buffer size
  - re-include `src/uart` in `.gitignore`
* Add in-band config mode over SID registers
  - this prepares usbsid for use as peripheral on Ultimate64 and TeensyROM
    - both implementations are still in development and not yet available
  - add key sequence on registers 1D-1F of a SID slot to enter config mode
  - add mailbox for config packets and replies on keyed slot
  - drop writes to other slots and mute SIDs while config mode is on
  - leave config mode on exit write, 5 s idle, SID reset and USB reset
  - add reply type M to write_back_data
* Add a runtime switch for the USB network interface
  - add config command `SET_USBNET` (0x8B), saves the network config and reboots on change, off by default
  - report its state in `READ_NETCFG` byte 61 bit 6 and its build option in `US_FEATURES` bit 1, bit 4 reports WiFi and Bluetooth only
  - present USB descriptors without the network interface while it is off, identical to a build without USB network
  - start lwIP, DHCP and the NSD server only while it is on
  - accept `WIFI_SET_HOSTNAME` on USB network builds, keep the switch on `WIFI_FORGET`
  - document the switch and its address conflicts in the firmware manual
* Add separate `_usbnet` firmwares for Pico2 boards to all release and test builds, with and without the embedded player
* Add blind clone chips for chips that cannot be probed or read back
  - the clone gate sets their SID type without probe and readback and reports it as unverified
  - send the board config SID types to blind chips at boot and on config apply
  - silent detection keeps the SID types of blind chips
  - `cfg_usbsid --clone-caps` shows when a chip has no readback
* Add clone chip SID type commands
  - add config commands `CLONE_SET_SIDTYPE` (0x5C), `CLONE_SYNC` (0x5D) and `CLONE_CAPS` (0x5E) with their `CloneStatus`, `ClonePersist` and `CloneCapsFlags` values in `usbsid_protocol.h`, socket and SID numbers are 1 based on the wire
  - support SIDKick-pico, ARMSID, ARM2SID, FPGASID, PDsid, BackSID and SIDEmu
  - change a SID type on a configured and probed clone chip only, verify its chip readback and update board config afterwards
  - push board SID types to clone chips with `CLONE_SYNC`, run a chip save for chips with an explicit save and save the board config
  - report a failed chip save or board config save of `CLONE_SYNC` in each SID byte of that socket that answered OK, absent SIDs keep their status
  - read the capabilities of a SID with `CLONE_CAPS` without bus access
  - answer busy while a configuration awaits confirmation, a heavy bus operation or a SID test runs, SIDs are in reset or paused, or the onboard player or emulator runs
  - document these commands in the firmware manual
* Add TESID chip type (10) and clone module
  - set SID type 6581 or 8580, volatile, TESID powers up as 8580
  - TESID R2 is write-only and blind, R3 adds readback
  - `cfg_usbsid` refuses `--clone-get` and `--clone-set` on a clone chip without a bus config with its own reason
  - list the `-chip` help from the chip type table
* Add an FMOpl variant mask and the SIDKick-pico Ultimate64 flag to `CLONE_CAPS`
  - report the FMOpl variants in reply byte 7
  - set flag `0x80` for a SIDKick-pico with Ultimate64 firmware, leave FMOpl out of the SID type mask and report byte 7 as 0, its firmware line comes from that socket's last version read
* Add clone chip options to `cfg_usbsid`
  - add `--clone-caps`, `--clone-set-type` and `--clone-sync` for the firmware clone commands
  - add `--clone-keys`, `--clone-get` and `--clone-set` for the settings of PDsid, ARMSID, ARM2SID, SIDEmu, SIDKick-pico (regular and Ultimate64 firmware), FPGASID (live values) and BackSID, type keys go through `CLONE_SET_SIDTYPE`
  - read the ARM2SID emulation mode, FM frequency reference, down-mix, pin connection and address map, all read only
  - add modifiers `--clone-dry-run` to print a sequence without sending it and `--clone-chip` to name the chip, a dry run with `--clone-chip` needs no board
  - check the feature bit, capabilities, socket config, configuration confirmation and chip identity before raw register access, wait at most 500 ms for each raw read
  - add a clone help page, `-h` shows the help section and `-h all` shows every section
  - add a `CFG_CLONE_TESTS` CMake option with the `cfg_clone_test` test target
* Add TESID settings to `cfg_usbsid`
  - add chip name `tesid` and keys `filter` (`normal`, `cb`) and `alt-triangle`, `alt-saw`, `alt-pulse`, `alt-noise` (`off`, `on`)
  - write only and lost at power off, a set reports them as unverified and `--clone-get` refuses them
  - send the four `alt-` keys in one write, keys not given are sent as off
  - document the keys in the clone chip manual
* Add a CC Map tab and live CC map support to the MIDI example tools
  - add a CC Map tab to `patch_editor.py` to set or unassign each function, reset to defaults, unassign all, save to flash and save or load JSON presets
  - verify every set, reset and preset with a DUMP and show a refusal on the row, as the device sends no ack
  - show a busy line and progress bar with per page status while reading from or writing to the device
  - scroll the CC Map tab with the mouse wheel and let the rows follow the window width
  - read the live CC map from the board in `patch_editor.py` and `cc_controller.py` for the CC sliders and numbers, fall back to the compiled defaults when the board does not reply
  - use the renumbered default CC numbers
* Add MIDI UART in config settings for RP2350A boards
  - add `Midi.uart_in` and `Midi.uart_pin` with per PCB pin table, default off on GPIO 17
  - add `SET_MIDI_UART` (0x63), `BOARD_MIDIUART` (18) and `CFG_IDX_MIDI_UART` (byte 50)
  - refuse MIDI UART in and clock link sharing GPIO 17, disable both at boot when stored together
  - log MIDI UART in and board clock link state in config overview
  - move `RESET_MIDI_STATE` from 0x63 to 0x62, breaks that command for v0.9.0 tools and firmware
* Add MIDI UART in to `cfg_usbsid`
  - read config byte 50, print `Midi UART in` and the `Board clock link (GPIO 17)` state, add `-mui N [GPIO]` to send `SET_MIDI_UART`
* Add MIDI UART in to the web config tool
  - add a MIDI UART in row with a per PCB GPIO list, hidden when byte 50 is 0, enable disabled while the clock link holds GPIO 17
* Add `-unen` to `cfg_usbsid` to switch the USB network interface
* Add in-band config option to config tool
  - add `-inband` flag and `inband` ini key, needs firmware 0.9.1
* Add in-band config option to web config tool
  - show and set in-band config mode, disabled for firmware older than 0.9.1
* Add "Newest uploads" view for SID Happens to web SID library
  - list tunes of uploads.json newest first, flat, above year folders
  - hide entry when uploads.json is missing or unusable
  - read uploads from renamed library folder `1_DeepSID-SID_Happens`
* Add a manual for the embedded C64 Midi applications and credit LukHash
  - rename the Cynthcart manual to the Embedded C64 Midi Applications manual with a section per application
  - document the CC and SysEx control, saving the application choice with `cfg_usbsid -sapp`, switching applications, the SID layout and the SID SYNTH CC list
  - describe the Windows SID SYNTH Editor and its VST3 plugin, how to point them at the USBSID-Pico midi port and why SID SYNTH has to be started first
  - point to the Neon Airlines album on Bandcamp for the official SID SYNTH manuals and bonus disk and add no copy of them
  - list SID SYNTH and the SysEx command `SYSEX_EMULATOR` (0x30) in the MIDI manual and rename its Cynthcart section to embedded C64 applications
  - point the MIDI, firmware and USBSID-Player manuals to the renamed manual
  - credit LukHash next to Paul Slocum in the README and update the README links to the renamed manual
  - regenerate the PDFs of the changed manuals
* Add PDFs of all manuals to release downloads
  - add `doc/make-pdf.sh`, makes PDFs of all manuals or of named ones
  - publish them as one zip with releases and tagged builds
* Add debug logging for USB Ethernet compilation option
* Add warning about `--mirror` command to `USBSID-Player manual` 
* Move shared global enums and defines into `usbsid_protocol.h` for cross repo use
  - header is included once per scope and carries no pragma once
  - no wire values change
  - anonymous enums are now named
  - from `config.h`:
    - `CommandBytes`, `ConfigSubCommands`, `ConfigIOBytes`
    - `EmulatorCommands`, `EmulatorUploadTypes`
    - `CloneChipIOBytes`, `SetConfigTypes`
    - the `USBNET_IP_MODE_*` ids as `NetModes`
  - move the `ChipType` enum typedef from `usbsid_constants.h`
  - move the `US_FEATURE_*` bit names as `USFeatures` from `USBSID.h`
  - move `CONFIG_BUFFER_SIZE` from `usbsid_defs.h`
  - move `SOCKET_BUFFER_SIZE`, `UPLOAD_PACKET_SIZE` and `UPLOAD_PAYLOAD_SIZE` from `USBSID.h`
  - move config indexes as `ReadConfigOffsets` from `USBSIDInterface.h`
  - remove the duplicated enums from the source headers
  - keep `TEST_FN` and `TEST_FN2` firmware-only in `config.h`
  - define the values the C driver API needs once as `USBSID_*` macros in a `_USBSID_PROTOCOL_DEFS_` section: feature bits, config offsets, reply sizes, player commands, upload types and `USBSID_FW_VERSION_BATCH_READ`
  - derive the `USFeatures`, `ReadConfigOffsets`, `SID_PLAYER_*` and `EmulatorUploadTypes` entries and `CONFIG_BUFFER_SIZE` and `SOCKET_BUFFER_SIZE` from those macros
  - add `USBSID_PROTOCOL_MACROS_ONLY` to include the macros without the enums, for C code that must not see the global enum names
  - align the macro and `CommandBytes` columns
  - use `CFG_IDX_*` for the reply offsets in `read_config()` in `config.c`
  - use `US_FEATURE_*` for the feature flag consts in `config.h`
  - name the remaining `read_config()` reply offsets as `CFG_IDX_*` in `ReadConfigOffsets`: socket one and two, LED, RGB LED, emulator app, CDC, WebUSB, ASID, MIDI and RX ring
  - use those names in `read_config()` in `config.c`
  - add the SID stream wire constants as `USBSID_*` macros and the `StreamConstants` enum, and remove their definitions from `globals.h` and `stream.h`
  - compare `STREAM_ITF_NUM` as an int in the interface number check in `usb_descriptors.c`
  - use `UPLOAD_FILE_PRG` for the PRG upload check in `config.c`
  - include `usbsid_protocol.h` in the config tool example and remove its duplicated command, sub-command and `SOCKET_BUFFER_SIZE` definitions from `cfg_usbsid.h`
  - replace the local file type enum in `send_sid.c` with the `USBSID_UPLOAD_FILE_*` macros from `USBSIDInterface.h`
  - license the header as GPLv2 or later, for use in GPLv3 projects
* Disable in-band config mode by default
  - add `inband_config` option, key sequence is ignored while off
  - add `SET_INBAND` (0x8A) with optional save, `BOARD_INBAND` (20) and READ_CONFIG byte 48
* Change the `cfg_usbsid` exit codes
  - exit with 0 for done or help, 1 for a board or transport failure and 2 for a usage error or a refused command, the first failure sets it
  - refuse an option with a missing value, which crashed the tool
  - report unknown options with exit code 2
* Change the MIDI config magic to `MID2`
  - discards every saved MIDI config blob (CC map, channels, patches, arp tables), the v3 migration path is no longer reachable
* Allow two SIDs per socket for a SIDKick-pico with Ultimate64 firmware
  - turn dualsid on during auto detection for both SIDKick-pico firmware lines
  - ask for confirmation once on PCB v1.5 with socket change detection enabled when such a socket is saved with dualsid off
  - take `6581` and `8580` (DigiBoost included) for SID 2 at A5 of the socket and refuse FMOpl
* Allow combining cfg_usbsid commands in a single call
  - run combinable commands in the order given instead of stopping after the first one: reads, clock, audio, socket and preset detection, mute, reset, flip, MIDI and app, network, detect and auto
  - keep the commands that end the run or reboot the board last: reboot, bootloader, save and reboot, clock link, rx ring, presets and ini import, export and default
  - defer `-s` to run once after all other commands wherever it is given, and run it before a command that reboots the board
  - drop the deferred save on a failed command or on help, nothing is saved after an error
  - fix `-dsid` swallowing a following option as its routine or address
  - fix `--config-defaults` reading past the argument list when the reboot value is missing
  - mark combinable commands with a superscript 1 in the help and explain the marking, the combining and the deferred save at the top
  - add a Save section to the config help listing which commands save themselves, which need `-s` and which have their own save
  - add combine examples to the config, features, network, manual and MIDI help sections
  - split the network help into WiFi/Bluetooth, NSD and USB Net sections, in that order
  - add `-unapply`/`--usbnet-apply` and `-unforget`/`--usbnet-forget` for USB Net builds, sending the same commands as `-wapply` and `-wforget`
  - point the USB network IP mode and static IP hints to `-unapply`
  - update the README help output to match `cfg_usbsid -h`
* Raise the NSD buffers on RP2350 to absorb WiFi latency
  - RP2350 (Pico 2 W, Pico 2 USB net): accept packet payloads of up to 16384 bytes, grow the write ring to 16384 entries, raise its TCP receive window to 16 segments, report BUSY above about 600 ms of queued cycles and accept writes again below about 500 ms
  - RP2040 (Pico W), not increased: keep 1024 byte payloads, 4096 ring entries, an 8 segment TCP receive window and BUSY above about 160 ms with writes accepted again below about 120 ms
  - print an NSD stats line once per second in debug builds
* Rejoin WiFi on changed credentials at `WIFI_APPLY`, without a reboot
  - changed SSID or PSK: drop a TCP NSD client, leave current AP and join with new credentials after 1 s
  - changed hostname alone: send a DHCP renew
  - unchanged settings do nothing
  - leave AP on `WIFI_FORGET`, radio stays powered
* Report WiFi RSSI in the `WIFI_STATUS` reply
  - grow the reply from 2 to 4 bytes: link, NSD session, RSSI valid and RSSI in dBm
  - show the RSSI with `cfg_usbsid -wifis`, a 2 byte reply counts as a read failure
* Recompute the SID addresses on a socket enable or dualsid change through `SET_CONFIG`
  - keep the FMOpl SID number in sync, a disabled socket or dualsid off sets freed SID types to `N/A`
  - set an `N/A` SID that regains an address to `Unknown`, a re-enabled socket or dualsid keeps a valid config
* Force unacknowledged configuration after `RESET_CONFIG` on v1.5+
  - set the confirmation state, switch the socket regulators off and save, with and without reboot, sockets stay off until acknowledged
* Ask for confirmation on every SID type change of a `MOS` or `Unknown` socket found by socket change detection (PCB v1.5)
  - include changes to and from `Unknown`, `N/A` and `FMOpl`, either a configured or a detected chip type counts
  - apply SID type changes on a clone socket without confirmation and log them
  - log SID types per socket with a detected change and fix the SocketTwo chip line showing SocketOne results
* Keep the SID types read during a preset change with preset auto detection in RAM only
  - apply detected `6581`, `8580` and `FMOpl` types to clone sockets whose detected chip matches the configured chip, chip type, enable and dualsid stay as configured and `MOS` and `Unknown` sockets keep their SID types
  - warn when a detected chip differs from the configured clone chip
  - save a preset with the SID type saved in flash for each active clone slot with a matching saved chip type and a saved `6581`, `8580` or `FMOpl` type, save every other slot with its live type and restore detected types in RAM afterwards
* Ask a clone chip for its SID type before the waveform test
  - read this type from PDsid, ARMSID, ARM2SID, SIDEmu and SID 1 of a SIDKick-pico with a new `detect_sidtype_by_chip()`
  - give `detect_sidtype_at()` a SID index argument and use this order in auto detection and `DETECT_SIDS`: chip answer, waveform test, reflex test for ARMSID and BackSID, `FMOpl` check for SIDKick-pico and ARM2SID
  - fix the reflex test replacing a waveform result on every BackSID
* Send SIDEmu SID type changes of `set_sidemu_sidtype()` through the clone chip checks
  - take `0` for `6581` and `1` for `8580` and refuse other values, the old code wrote a value as a command to offset `$ff`
  - change a configured and probed SIDEmu only, verify its readback and update the board config in RAM
  - refuse while the board is busy
* Move NSD write ring out of the firmware image, network builds shrink by 64 KB of flash
* Leave PDsid config mode after chip detection, SID type read and SID type set, wait 4 cycles instead of 33 ms between config writes of the read and set
* Drop board FMOpl on the first SID of a socket that becomes a SIDKick-pico
  - set SID 1 to `Unknown` with a log warning after a chip type command or chip detection and at apply of a saved config
  - leave SID 2 as is and save nothing
* Refuse board FMOpl on the first SID of a SIDKick-pico socket
  - refuse it in `SET_CONFIG` SID 1 type and `BOARD_FMOPL`, log the refusal and keep its config, replies do not change
  - skip the detection FMOpl probe on that SID
* Set the SID 2 IO pin of a SIDKick-pico with regular firmware to A5
  - set config byte 10 to A5 with each SID type change and with a chip save of `CLONE_SYNC` when the socket has dualsid on, a freshly flashed chip holds CS and its SID 2 never answered
  - restore this byte together with its type byte when a readback fails
  - leave this byte alone on Ultimate64 firmware, it holds the SID 2 volume there
* Stop a SIDKick-pico clock update from writing the FM volume on Ultimate64 firmware
* Remove clone chip feature bit from US_FEATURES
* Check firmware version before clone chip commands in cfg_usbsid
* Update the MIDI examples to the renumbered default CCs
  - use the new default CC numbers in the Strudel and TidalCycles examples, for example `CC_FMEN` is CC 31 and the embedded application CCs are 117-119
  - update the VMPK instrument definition and extra controllers file to the new numbers
* Comment out unused clone chip config in the web config tool
* Build tools in full static without dependencies
* Publish a tagged build with failed platforms too, with the downloads that were built
  - upload `tools.zip` with the tools that were built, replace it on a re-run
  - keep the release a draft when nothing was built
* List the commits since the previous tag in the release text of tagged development builds
* Build macOS arm64 tools on Gitea too, on an Intel Mac
* Document CC remapping in the MIDI manual
  - add a "Remapping CCs" section with the function ids, the refusal rules, unassigning, the SysEx 0x2C-0x2F frames and the flash save behavior
  - add the CC map SysEx commands to the SysEx command table
  - describe that downgrading to firmware without the CC map and upgrading again can leave a stale map in flash
  - update embedded application enable, disable and reset CC numbers to 117-119 in the MIDI and Embedded C64 Midi Applications manuals
  - update the default CC numbers that changed in the MIDI 1.0 conform renumbering
  - regenerate the MIDI and Embedded C64 Midi Applications manual PDFs from updated sources
* Document NSD timing, reset and stop behavior and playing over NSD with usplayer
  - describe the one cycle the NSD server takes off every delay and the TRY_RESET register clear in the software and firmware manuals
  - describe the mute at FLUSH and session end and the TRY_SET_FM_OPL answers
  - add a section to the USBSID-Player manual about usplayer --output=nsd, the overhead default of 0 and the software audio fallback
* Document TESID and blind clone chips in the clone chip manual
  - add TESID to the chip lists, the overview and the power off table
  - describe manual chip type setup and what auto detection does to a TESID socket
  - add a section on blind chips: board config as source, unverified type changes, refused get and set
* Document `USBSID-Player`, `RetroDebugger` & `SidplayFp in software manual
* Document playing on a HardSID 4U or UPlay with `usplayer` in the USBSID-Player and software manuals
* Document INI file writing, socket hotflip, audio switch toggle, SIDKick-pico defaults and SID mute in the ConfigTool manual
* Retake ConfigTool manual screenshots of the features, debug and SIDKick-pico screens with their new buttons
  - list which settings of an INI file are not written to the board and warn about chip types and socket voltage
  - regenerate the PDF
* Update tested state of clone chips + regenerate PDF
* Credit Chordian and DeepSID for SID Happens tunes on web pages
  - style links on About page to stay readable on blue background
* Stop `cfg_usbsid -skpico -w` forcing panning, balance, digi detect and, on Ultimate64 firmware, the FM volume
  - keep register read turned on and reset an out of range clock speed to PAL
* Fix a SysEx over 64 bytes writing past the stream buffer
  - drop a SysEx that fills the 64 byte buffer instead of passing a truncated message to `process_sysex()`
* Fix the ASID buffer writing past its end when it grows
  - move the tail of wrapped data to the new end when the start portion does not fit in the added space
  - keep the write index inside the buffer and hold the buffer IRQ during the move
* Fix a SIDEmu ID read writing past the end of its buffer, store at most 16 characters
* Fix crashes and wrong config fields in `cfg_usbsid`
  - use a matching socket struct type for `-sock` options, the old type read and changed wrong fields of a config copy
  - stop an out of bounds loop in `-command fe`, which wrote and printed past its 63 byte buffer
  - warn about an unknown ini value, which crashed the config import
  - check every line of an ini file before any send, an unknown value, a clock rate outside the firmware list, a bad RGBLED number, a parse error or FMOpl enabled without a usable SID sends nothing to a board and exits with code 2
  - accept the NTSC2 clock rate 1022730 on an ini import and with `-w -c 4`, an unsupported clock index was sent for it before
  - check the value count of `-command` before any read, missing values send nothing and exit with code 2
  - accept only 1 or 2 as `-sock` value
  - add SIDEmu to `-chip` help, the README and a chip type comment of exported ini files
  - update example ini files to the current layout
  - stop `-w -c N -l 0` from locking the clock rate and refuse a negative `-l` value
  - refuse `-command` with more than 64 values, command byte included, with exit code 2 and without sending the frame
  - refuse `-config` with more than 62 values with exit code 2 and without sending the frame, longer input wrote past its 64 byte buffer
  - stop `-import` and `-export` from reading before the start of file names shorter than 4 characters
  - bound the SIDKick-pico version print to its 32 byte buffer
* Fix the firmware config check resetting a saved NTSC2 clock rate (1022730) to its default and rebooting
* Fix flipping sockets with 3 SIDs
  - add flipped addresses for one SID in one socket and two in the other, a hotflip left one SID silent and the flipped setting did nothing
  - toggle the flipped setting on a hotflip, a config save and a socket change detection keep it
  - recompute SID addresses on a changed flipped setting through `SET_CONFIG`, PCB v1.0 to v1.3 only stored it
  - keep FMOpl on its SID after a hotflip
  - ignore the flipped setting while sockets are mirrored
* Fix mixed and mirrored settings through `SET_CONFIG` leaving SID addresses unchanged until a preset or detection
* Fix `cfg_usbsid -skpico --default-config` setting SID 2 volume to 0 on SIDKick-pico Ultimate64 firmware
* Fix `cfg_usbsid` refusing its USB network options on USB network builds
* Fix the ARMSID configuration read sending `F` (0x46) instead of 0x49 to `$1e` for type, voltage and filter queries
* Fix NSD timing, reset and stop behavior to follow the protocol
  - take one cycle off the delay of every write and read the NSD server plays, the PIO delay timer waits the delay plus one cycle, a client delay then equals the delay between two events
  - keep the BUSY cycle accounting on the client delay
  - clear the registers of every active SID in TRY_RESET after the reset pulse, clone chips keep registers over a pulse and tunes that skip registers started wrong after a USB play
  - mute the SID chips and clear the FM OPL device when a session closes, not only on FLUSH
  - answer TRY_SET_FM_OPL in protocol order: OK for a state change that is none, ERROR when enabling without an FM OPL socket, BUSY until quiescent, then reset the chip on enable and clear it on disable
* Fix garbled ASID playback after a full buffer
  - drop a whole write or a whole frame when there is no room, never a part of it
* Fix ASID writing to a stopped buffer when a tune resumes after a pause
  - start the buffer on messages for SID 2, 3, 4 and FMOpl too, not only for SID 1
  - keep the buffer IRQ from stopping the buffer while a message is written
* Fix fast ASID tunes that start slow and lose notes after some seconds
  - follow players up to 16x speed, it was 6x at most
* Fix ASID output of the web player for multispeed and multi SID tunes
  - send the frame time of multispeed tunes, they played too slow
  - send the SID type of every chip, not only of the first
* Fix silent ASID after a size reset of a grown buffer
  - move unread data to the start of the buffer when its size goes back to default, drop it only if it does not fit
* Fix a tone that keeps ringing after an ASID player pauses
  - play the last two frames of the buffer 50 ms after a player goes quiet, they were never played
* Fix a tone that can ring on after ASID play stop
  - stop the buffer before the SID registers are reset, a queued frame could play after it
* Fix onboard player using SID layout of previous file for an uploaded PRG/P00
  - set SID count and addresses from socket configuration before a program starts
  - apply socket layout and FMOpl SID to a PRG/P00 too
* Fix external clock detection on a line held high
  - report an external clock only with 1 or more low and 2 or more high samples out of 20, a stuck level falls back to the internal clock
  - log the high and low counts, fixes the clock link freezing SID detection when GPIO 17 idles high
* Fix SID clock side-set setup without clock link
* Fix `get_audio_switch` always returning `true`
* Fix the FMOpl write of `cfg_usbsid`
  - send the FMOpl SID number derived from imported socket SID types on a config import, which cleared this assignment before
  - warn and exit with code 2 on an import with FMOpl enabled and no SID that can hold it, no FMOpl command is sent
  - send `-fm 1` after other `-w` settings with a SID number from the board config, warn and exit with code 2 when no SID can hold FMOpl, `-fm 0` clears FMOpl
* Fix FPGASID diag readback values
  - read select pins from diag register $0E instead of $0D (PCA revision)
  - reset static clock period sum before each loop of 10 reads, a leftover value corrupted reply bytes 12..13 and printed clock
  - carry full 8 byte unique id in reply bytes 14..21
  - move slot bytes to 22..33 (SID1 A, SID2 A, SID1 B, SID2 B), bytes 34..61 are zero and reply length stays 64 bytes
* Fix off-by-one in READ_CLONECHIP chip type check
* Fix the LED not blinking on `pico_w` and `pico2_w` builds without network support while a configuration awaits confirmation (PCB v1.5), restore its state afterwards
* Fix web `Config` tab staying open in modes without WebUSB
  - a direct `/config` visit in ReSIDfp or ASID mode returns to `Player`
* Fix a parallel build race on the PIO headers
  - generate the PIO headers of each firmware target into its own `pio/<target>/` build directory, targets no longer rewrite a shared header while another one compiles
* Fix manual PDFs failing to build on Ubuntu 26.04
* Fix regex tag catching in release workflows by changing them to globs
* Fix typo in `Embedded C64 Midi Applications` manual

#### Version: 0.9.0
* Add batch READ of up to 63 registers
* Add Network SID Device (NSD) server over WiFi for pico_w/pico2_w
  - Add Bluetooth Classic SPP transport for the same NSD protocol
  - NSD server uses protocol version 5
    Add remote enable/disable of FM OPL on a SID socket
  - FM OPL over NSD follows the spec
    - TRY_WRITE_EX/TRY_READ_EX $DF40 = FM OPL address port, $DF50 = data port
    - any other $DFxx address writes nothing and keeps its delay
    - replaces the private form ($DF00 plus OPL register as one entry)
  - TRY_SET_FM_OPL resets FM OPL on enable, BUSY when MIDI or ASID holds the bus
  - Needs USBSID-Player newer than v1.4.0 for FM OPL over NSD
  - Builds with WiFi/Bluetooth NSD get the _net filename suffix
  - Fix TRY_READ_EX accepting an FM OPL address ($DF00-$DFFF) as read target
  - Apply NSD enable, port and discovery settings live, no reboot needed
  - Fix NSD listener failing to bind after a board initiated close
  - Fix NSD pending cycle count race between the two cores
  - Reads and resets wait for queued writes to play out
  - Fix NSD registers $80 and up (SID 5-16) aliasing onto SID 1-4
  - TRY_SET_SID_COUNT accepts 1-16 SIDs (was 1-8)
  - MUTE drops queued writes of the muted voice
  - Increase NSD write ring to 4096 entries
* Add IP-to-Bluetooth NSD bridge example for TCP-only NSD clients
* Add WIFI_READ_IP config command (WiFi state and IPv4 address)
* Add dedicated WebSerial CDC interface for Windows
* Add bus ownership arbiter for USB, NSD, onboard player and MIDI
* Add USB RX ringbuffer for incoming USB CDC and Vendor (WebUSB) packets
* Add USB RX ringbuffer setting to cfg_usbsid (-rxring, ini import and export)
* Add USB RX ringbuffer setting to the web config
* Add experimental Multiboard clock link (wire RX/PHI2 pin to all boards)
* Add experimental SID register stream on vendor interface 7
  - only built with -DENABLE_SID_STREAM=1, sets US_FEATURES bit 6
* Add command to get the state of the audio switch (v1.3+ only)
* Add SFX/FM OPL detection fallback for ARM2SID with unknown SID type
* Add SIDKICK-pico config mode, profile read/write and clock speed functions
* Add build gated CDC-NCM firmware feature for testing NSD over USB on non WiFi capable Pico boards
* Add ffwd for the onboard player
* Add net config read as struct buffer
* Add preset auto detect and two preset buttons to the web config
* Add READ_PROBE_DEBUGGING as optional debug item
* Add separate debug flags for CDC and vendor event logging
* Add video standard badge to the web player
* Add config panels over Web Serial to the web config tool
* Add Volume, reSIDfp and FM sliders to the web player
* Add WiFi/Bluetooth NSD commands to commandline configtool
* Add help menu's from commandline tools to dedicated README's
* Add missing drivers section to all docs that require it
* Add Gitea Actions workflows
* Add apt installation retries for linux in build scripts
* Merge Cynthcart into the onboard USBSID-Player builds
  - both get the _em filename suffix
  - pico2_w boards have a single em_net filename suffix
* On pico1_w boards the emulator and wireless are too large to run together
  - these boards have separate builds for _em and _net filename suffixes
* Change cfg_usbsid and send_sid to use USBSID-Pico-driver
* Document clock link, preset detect, clock rates and FMOpl SID number
* Document USB hub and cable effects on demanding tunes
* Hold WiFi polling during SID reset, clock rate change and SID auto detect
* Move SIDKICK-pico code into its own source file
* Move the web player library to Visuals
* Remove reset SID when already resetting SID registers before the call
* Remove telemetry option from buildscript
* Reorganise source file layout
* Send ASID FM OPL register writes through the ASID ring
* Skip save and reboot when LINK_CLOCK value is unchanged
* Split cfg_usbsid help menu into parts, add extra help arguments
* Update GitLab CI
* Update manuals
* Update SIDKICK-pico clock profile on clock rate change
* Update web config tool with new USBSID-Player code
* Validate ASID FM OPL message length
* Validate ASID write order packet
* Website SEO + improvement
* Fix ASID write order (0x30) applied to the wrong registers
* Fix ASID writing $00 to register 0 after boot, 255 cycle waits dropped
* Fix SID register reads overwriting the register mirror on real SIDs
  - only $19-$1C are readable, clone chips keep full readback
* Fix buttons in mobile view of the web config tool
* Fix case fallthrough in embedded player config commands and remove misplaced boolean
* Fix cfg_usbsid preset detect and clock list, add clock link option
* Fix cfg_usbsid READ_CONFIG byte 6 parse, external_clock reads bit 0 only
* Fix dangling CDC and WebUSB interface pointers
* Fix failing MacOS 14 workflow build
* Fix IRQ badges of the web player blinking on tunes that toggle timers
* Fix PSIDdrv value, play button state and refetch in the web player
* Fix read-only config queries claiming the SID bus and never releasing it
* Fix response on VENDOR_REQUEST_WEBUSB
* Fix RSID driver placement and post-init interrupt in the web player
* Fix send_sid -sid - losing the tail of the tune and play time 0
* Fix send_sid not sending the last byte of the play time
* Fix stale PSIDdrv address badge in the web player
* Fix toggle mono/stereo causing a playing freeze
* Fix USB control request logging printing over UART during play
* Fix vendor endpoint toggles not reset on SET_INTERFACE
* Fix WebUSB reconnect after a refused or failed open
* Fix Windows builds failing due to mingw64 deprecation
* Fix write_debug queue size per pico type

#### Version: 0.8.0
* Add full MIDI implementation overhaul
  - add flash-backed MIDI config storage
  - add engine, handler, queue, voice, patch and arp table modules
  - add MIDI clock control and sid bus spinlock
* Add FMOpl (OPL2/3) MIDI control, fixes and new config item support
* Add MIDI patch and arpeggiator table examples
* Add MIDI example tools (CC controller, patch editor)
* Add VMPK/Strudel/TidalCycles MIDI examples
* Migrate embedded Cynthcart to the onboard USBSID-Player, add cc variant
* Add embedded USBSID-Player for Pico and Pico W (rp2040) builds
* Deprecate and remove "Adorable" onboard C64 emulator (emudore) support
* Fix SIDs getting disabled on USB dismount
* Fix last_preset config setting for all PCB versions
* Guard ASID writes during reset and while ASID is disabled
* Fix stale DMA functions
* Add overclock warning (250MHz) for embedded Player and Cynthcart
* Fix compilation error caused by octal-looking version numbers
* Update GitHub and GitLab CI build workflows
* Update firmware, Cynthcart, PCB v1.0/v1.3/v1.5, Configtool and Player manuals
* Add docstrings across source, add extra compiler attributes

#### Version: 0.7.7
* Fix board -> host WebUSB writes to be 64 bytes
* Add mute/clear to prevent lingering OPL audio
* Fix WebUSB config read
* Remove deprecated item

#### Version: 0.7.6
* Add and implement new onboard SID player features
* Add default support for song lengths to send_sid
* Update web config tool
* Update buildtools workflow

#### Version: 0.7.5
* Optimize Vu handling, fix Vu on embedded play without USB
* Fix ASID regression
* FMOpl fixes and added support for new config items
* Fix timing issue in detect_all, fix issue in update_probe_config_from_detection
* Fix FPGASID detection leaving it in config state
* Guard buffer overrun in buffer tick
* Fix SKPico firmware type detection
* Force RP2350 to 250MHz with onboard SID Player
* Add CDC interface guard, remove unused RAM pointers for SID Player
* Fix claim/detach/release/unclaim kernel driver issues in CLI config tool
* Update CLI config tool for new features
* Update config-tool-web with USBSID-Player only handlers
* Add Cartridge Case by spotUp, v1.5 remix by LouD

#### Version: 0.7.4
* Add new USBSID-Player for Web, add player supporting code
* Fix v1.5 regression in SID play after socket change detection
* Update Vendor class (WebUSB) for new web player

#### Version: 0.7.3
* Fix voltage apply when saving config without reboot
* Return last_preset in config buffer
* Set current preset based on current config (v1.5+ boards)
* Add web player URL loading

#### Version: 0.7.2
* Fix FPGASID config address display error
* Fix disable-autodetect feature for the config-tool GUI to work correctly
* Add additional SID player commands
* Add USB command to read compiled USBSID features
* Add v1.3 KiCad files, update v1.3 gerbers/schematic/BOM, add v1.3 OSHWA certification
* Add Volume-daughterboard files (v1.5 hardware), add v1.5 BOM and schematic
* Consolidate build pipelines into a single GitLab CI runner
  - Fix race conditions and toolchain errors in build pipeline
  - Enable Windows and MacOS ARM builds on gitlab.com

#### Version: 0.7.1
* Add init READ/WRITE CHIPCONFIG commands
* Add init READ/WRITE CLONECHIP commands
* Add GET_AUDIO config command
* Enforce stdio_flush after each UART log write
* Add required config commands to header

#### Version: 0.7.0
* Add initial v1.5 PCB support
  - Fix voltage set order to stop clone SIDs misbehaving
  - Fix incorrect packet length on reads (must be 64 bytes for WebUSB)
* [BREAKING CHANGE] Rewrite configuration logic, improve and clear up logging and SID/chip detection
  - Add limited ARMSID, PDSID and BACKSID support
* Add SIDEmu detection and support
* Add FPGASID preset support
* Change midi->SID control to a user defined channel, save settings per channel (like an instrument)
* Enable direct Midi access even when onboard emulator is present
* Rename midi_cc to midi_defs
* Deprecate usbsid_doubletap
* Add Cynthcart VST (by Raros)
* Add first iteration of new webconfig tool
* Header cleanup: internalize externs
* Add stdio_flush during PIO bus setup/sync, fixes memory corruption
* Add workaround for lingering data in the vendor fifo
* Fixes for new SKPico firmware versions
* Stall Core1 until completely finished booting, add Firmware compilation log type

#### Version: 0.6.4-BETA
* Fix onboard SID player playback issues

#### Version: 0.6.3-BETA
* Log USBSID version at end of boot, reset SIDs at end of boot
* Add PDSID detect and SID type config, rework auto detection
* Start rebuilding native Midi
* Fix assertion panic on invalid raster_pio value
* Add webconfig tool source
* Add VirtualMidiPianoKeyboard instrument file for embedded Cynthcart

#### Version: 0.6.2-BETA
* Add socket flip command to config-tool
* Reset SID registers after socket flip/change
* Fix lockups when using register r10 without verification
* Add GitLab CI config
* Add warning/error logging for ASID buffer rate and overflow

#### Version: 0.6.1-BETA
* Add config option to flip sockets at runtime (1 <--> 2)
* Add single SID socket 2 config option
* Re-introduce ASID (ring)buffer for write_ordered messages (e.g. SIDFactoryII), add set_asid_env
* ASID handling overhaul
* Fix hardfault/lockup on RP2350 when toggling the mono/stereo pin
* Fix RP2350 boot freeze waiting on a semaphore
* Fix clockcycle_delay for RP2040 with chained DMA channels, move to bus.c
* Logging overhaul
* Also reset the writeorder when midi/asid is no longer mounted
* Add shortcuts to command line arguments
* Add custom naming parameter to build scripts, add MacOS support

#### Version: 0.6.0-BETA
* Add first iteration of onboard SID player (PRG support, tune skip, buffer)
* Add first iteration of onboard C64 emulator (emudore based Cynthcart)
  - Add shared memory support between core0/core1
  - Increase midi->cynthcart queue size
* Overclock RP2350 for onboard SID player, optimize build to -O3
* Add Pico2 RGB support
* Fix muting of all volume ($18) registers
* Add PDSID type switch command, clone SID config commands, config error check + fallback
* Add non-cycled direct PIO write operation
* Add optional cycled_delayed_write_operation and cycled_write_operation_nondma functions
* Split gpio.c into separate files, add clock counter
* Rework branch prediction, remove endless loop workaround
* Fix SID register reset
* Fix sid_memory not cleared by clear_sid_registers
* Move bus bit related settings into set_bus_bits
* Disable unsupported DMA type on RP2040
* Start re-implementation of Midi handling
* Add first iteration of UART SID writes
* Add build script for CLI config tool
* Update GUI config tool (credits @ISL/Samar)
* Add v1.3 gerbers, update v1.0 BOM, OSHWA certification for v1.0 PCB
* Add Dual USBSID-Pico C64 Case (by OlefinMakes)

#### Version: 0.5.0-BETA
* Add autodetection routine to first boot on new firmware and default firmware settings
* Double tap the reset button to start autodetection routine
  - This only works on Pico1 (rp2040) boards!
* Improve SID and Clone detection
* Add custom Sysex command for Stereo/Mono switch (v1.3 PCB only)
* Add PCB version to USB ProductId
* Disable fifo buffer for USB Vendor class (WebUSB) for faster writes
* Add support for ordered ASID writes
* Start rework ASID handling for sidfactory2 (thanks @thomasj)
* Rework config handling at runtime
* Add initial FPGASID support
* Fix SID reads for FPGASID
* Lots of minor changes and fixes
* Code splicing into separate files for readability

#### Version: 0.4.0-BETA
* Fix SID reads
* Fix bug causing mirrored SID config from working
* Fix ASID/Midi cutoff during play
* Fix ASID play on Pico2 not working
* Fix reset reason not working on Pico2
* Fix Pico2 default config error withing same fw version
* Improve buffer handling
  - migrate for loops into state machines
* Improve SID test runs
  - add option to stop tests
  - run tests from Core 1
* Improve and compress Vu (RGB) LED handling
  - migrate Vu LED PWM into PIO PWM
  - remove use of large RGB lookup table
* Improvemets in SID bus handling
* Improve bootup sequence
* Update TinyUSB API use
* Update NTSC clockspeeds
* Update SDK dependency to 2.1
* Add support for PCB v1.3 audio switch
* Add reserverd flash partition for persistent storage
* Add optional clockrate locking
  - this locks the clockrate in config, it can no longer be changed
* Add workaround fix for SID3 not always working
* Add FMOpl support (Clone SID only)
* Add Pico2W support
* Add auto config website opening on default config

#### Version: 0.3.0-BETA
* USB buffer handling overhaul
  - Add support for incoming packets of variable sizes
  - Add more command types
  - Add commands for WebUSB
* GPIO init overhaul
  - Fix DMA panic on Pico_w
  - Add syncing of PIO's
  - Add stream buffer support
  - Add check for Clone type sid to reset_set SKPico does not handle resets very well
  - Move SID clock functions to GPIO
* PIO bus overhaul
  - Add support for clock cycle writes
* Add 4x SID support to ASID handler
* Rework config handling
  - Add optional command for retrieving socket config only
  - Split apply_config into separate functions
  - Update/Fix SID type detection
    - Add delays between detection commands
    - Add retry to try 3 times if detection fails
* General code rework
  - Move util functions into separate util file
* Update web config tool
* Update examples
  - Add cli config-tool
  - Add USBSID-Pico-driver repo
  - Add SidplayFp repo
  - Add libSidplayFp repo

#### Version: 0.2.3-BETA
* Add workflow for auto version release build
* Fix issue in SID tests not stopping
* Add Support for Pico2 (rp2350) green board
* Add Support for PicoW (rp2040) green board
  - NOTE: Due to the LED being used by the WiFi chip there is no VU support
* Rename Vue to Vu 🤦‍♀️
* Remove `__builtin_` function calls

#### Version: 0.2.2-BETA
* Add direct SID functions
  - Detect SID type
  - Test SID voices
* Add config commands for SID testing functions
* Add function to clear SID registers without SID reboot
* Add some debug logging
* Update config handling
  - Add direct SID functions
  - Add version retrieval support
  - Check if set clockspeed is correct or se default
  - Fix write functions
  - Fix some values on SID count change
* Update USB descriptors
  - Add version in manufacturer string
* Enable CC's for bank 9 (temporary workaround)
* Refactor some whitespace
* Start work on support for PicoW and Pico2 boards

#### Version: 0.2.1-BETA
* Start on update for Midi handling
  * Details will follow at a later time when finished
* Fix ASID play
* Fix config save error

#### Version: 0.2.0-BETA
* Basic Midi support
  * Fixed to 6 voices polyfonic with 2 SID's up to 12 voices with 2x SKPico.
* WebUSB support
  * Proof of concept available in examples folder
  * Currently uses an adapted version of Hermit's emulator
* Improved GPIO handling
  * Bus control via DMA and PIO for cycle exact writes and reads
* Customizable config (config tool in development) 

#### Version: 0.0.1-ALPHA
* Basic working functions
  * Multiple firmware binaries per config type
  * SID control via GPIO
  * USB support
    - see examples
  * Midi support
    - messy and unfinished
  * ASID support
    - basic functionality
  * Onboard LED works as VU
    - RGB LED support for clone Pico boards
