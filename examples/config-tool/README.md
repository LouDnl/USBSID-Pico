# USBSID-Pico commandline configtool

## Help menu
```shell
❯ cfg_usbsid -h all
------------------------------------------------------------------------------------------------------------------------
USBSID-Pico commandline configtool
For the tool to work correct, this tool requires firmware v0.2.4 and up

Usage:
$ cfg_usbsid [arguments]

Some commands can be combined in a single call, there is no need to run the tool once per command.
Commands marked with a ¹ can be combined and run in the order given, for example:
  $ cfg_usbsid -sc 1 -lc 1 -sau 1 -s
Commands without a ¹ run alone or must come last, they end a run or reboot the board.
A '-s' is deferred: it saves once after all other commands, wherever it is given.

--[HELP]----------------------------------------------------------------------------------------------------------------
  -h all,   --help all          : Show full help message with all sections
  -h itm,   --help item         : Show item help message, items are:
                                  all,help,options,sidchips,clone,config,features,network,presets,ini,manual,midi,other
                                  or the first three letters of each item
  -h,       --help              : Show this help message
¹ -v,       --version           : Read and print USBSID-Pico firmware version
  -lb,      --list-boards       : List every attached board's serial number and exit
  -b=ID,    --board=ID          : Connect to board ID (index from -lb) or serial, default first board
  Exit code:                      0 done or help, 1 board or transport failure, 2 usage error or refused
--[OPTIONS]-------------------------------------------------------------------------------------------------------------
  -reboot,  --reboot-usp        : Reboot USBSID-Pico
  -boot,    --bootloader        : Reboot USBSID-Pico to the bootloader for firmware upload
  -skpico   --sidkickpico       : Enter SIDKICK-pico config mode (skips any non skpico command following this command)
--[CHIP/SIDS]-----------------------------------------------------------------------------------------------------------
  -sidtest N                    : Run SID test routine on available SID's
                                  0: All, 1: 0x00, 2: 0x20, 3: 0x40, 4: 0x60
  -stoptests                    : Interrupt and stop any running tests
¹ -auto N,  --auto-detect-all N : Send run autodetection routine command to device and reboot
                                  0: Save, load and apply config
                                  1: Save to flash and reboot (default if not supplied)
¹ -dsid N,  --detect-sid-types N: Send SID autodetect command to device, returns the config as with '-r' afterwards
                                  Leave N empty for sid detection in both sockets (updates but does not save config)
                                  Provide N to detect with a method below (does not update config, logs to uart)
                                  0: Voice 3 oscillator detection routine
                                  1: Voice 3 waveform detection routine
                                  2: Reflex detection routine
                                  3: Voice 3 delayed waveform detection routine (Some clones)
¹ -dclone,  --detect-clone-types: Send clone autodetect command to device, returns the config as with '-r' afterwards
                                  Clone chip type and capability commands: see `-h clone`
--[CLONE CHIPS]---------------------------------------------------------------------------------------------------------
  Needs firmware with clone commands. S = socket 1 or 2, N = SID 1 or 2 in that socket
¹ --clone-caps [S [N]]          : Show what the clone chip of each SID can do: chip, SID types, variants, persistence, flags
                                  No arguments lists all four SID's, S alone lists both SID's of that socket
¹ --clone-set-type S N TYPE [VARIANT]
                                : Set SID type of a clone chip and update the board config
                                  TYPE: 6581, 8580 or fmopl (or 3, 2, 4), no fmopl for a SKPico with Ultimate64 firmware
                                  VARIANT: 0 (default, chip default) to 7 or a name, default 0
                                  Names: digiboost (SKPico 8580), r2 r3 r4 r4ar (SIDEmu 6581), r5 (SIDEmu 8580),
                                  custom1 custom2 custom3 (SIDEmu)
¹ --clone-sync [MASK]           : Save clone chips that need an explicit save and save the board config
                                  MASK bit 0 socket 1, bit 1 socket 2, 0 or empty for both
                                  Prints the status of each SID, not selected sockets are shown as such
¹ --clone-keys [CHIP]           : List settings keys, values and flags of the clone chips, needs no board
                                  CHIP: pdsid, armsid, arm2sid, skpico, sidemu, fpgasid, backsid, no argument lists all
¹ --clone-get S N [KEY ...|all] : Read settings of the clone chip, prints KEY=VALUE lines, no key or 'all' reads every key
                                  The values are valid input for --clone-set, read only keys are refused there
¹ --clone-set S N KEY=VALUE ... : Set settings of the clone chip, all pairs in one session, each is read back and verified
                                  Live only: the chip keeps them in RAM, there is no flash save except '--clone-sync'
                                  VALUE: a name or a number, a bare number is the index of a name, for example
                                  `--clone-set 1 1 filter-8580-central=6khz` or `osc2=off pot-smoothing-x=5`
                                  Type keys (type, model, sid1-type, sid2-type, sidS-quick-type, filter) go through the firmware type command, never a bus write
                                  SKPico, FPGASID: N is ignored, key name picks SID. SKPico writes the whole 64 byte profile live (never flash),
                                  keys differ on Ultimate64 firmware (fm-volume, sid2-volume), FPGASID is never stored, its sid2- keys need FPGA revision 7
                                  SKPico sid2-type 4 and up: regular firmware fmopl fm-passive, Ultimate64 firmware 6581-pst 8580-pst 8580-boost-pst
                                  Ultimate64 firmware writes sid2-type none and pst values with the profile (no FMOpl),
                                  board config keeps its SID 2 type
                                  SKPico fw-version is the version string, Ultimate64 firmware shows /UDAC64 or /UPWM64
  --clone-dry-run                 : Modifier for get, set, set-type and sync: print the register sequence, send nothing
  --clone-chip NAME               : Chip for the keys, with --clone-dry-run no board is needed (offsets are shown relative to chip base)
                                  With a board this chip must match the socket's chip type, else nothing is sent
  Raw access: chip, acknowledged config, mirror state and chip identity are checked before a sequence.
  Raw reads wait at most 500 ms for a reply, a read without reply fails its command (exit 1), exit steps still run.
  Press Ctrl+C once to stop after the current step and twice to end this tool.
  Before a type change or sync the board is probed, a busy board (config awaiting '-ack', SID tests,
  reset or pause, a heavy operation) gets nothing sent. A type change can take several seconds.
  Combine:                        `cfg_usbsid --clone-set-type 1 1 8580 --clone-sync`
  Save:                           Use '--clone-sync', not '-s', to store clone chip type changes
                                  The type is set in chip and board config together, do not set it with '-w'
  Exit code:                      0 ok, 1 failure (firmware status not OK, no reply), 2 refused or bad argument (nothing sent)
                                  A failing clone option ends the run, later options are not executed
--[CONFIG]--------------------------------------------------------------------------------------------------------------
¹ -r,       --read-config       : Read and print USBSID-Pico config settings
¹ -rc,      --read-clock-speed  : Read and print USBSID-Pico SID clock speed
¹ -rs,      --read-sock-config  : Read and print USBSID-Pico socket config settings only
¹ -rn,      --read-num-sids     : Read and print USBSID-Pico configured number of SID's only
¹ -ack,     --acknowledge       : Acknowledge the configuration to apply socket voltage (v1.5+ only!)
                                  __MAKE SURE YOU READ AND VERIFY THE CONFIG FIRST!__  (v1.5+ only!)
¹ -a,       --apply-config      : Apply the current config settings (from USBSID-Pico memory) that you changed with '-w'
¹ -s,       --save-config       : Send the save config command to USBSID-Pico
  -sr,      --save-reboot       : Send the save config command to USBSID-Pico and reboot it
¹ -rl,      --reload-config     : Reload the config stored in flash, does not return anything
¹           --config-defaults   : Reset USBSID-Pico config to defaults
                                  Add optional positional argument `1` to reboot USBSID-Pico afterwards
  Combine:                        `cfg_usbsid -r -rc -rs -rn` or `cfg_usbsid -a -s`
  Save:                           '-s' saves once after all other commands, wherever it is given
                                  Saved by each command itself: -lc, -sau, -sad, -pad, -ack, -sapp and the presets
                                  Needs '-s': -sc, -tau, -lau, -flip, -dsid, -dclone, -inband and all '-w' settings
                                  Has its own save: WiFi/NSD with -wapply, USB network/NSD with -unapply, MIDI with -mss
--[FEATURES]------------------------------------------------------------------------------------------------------------
¹ -mute                         : Mute all SID's
¹ -unmute                       : Umute all SID's
¹ -reset,   --reset-sids        : Reset all SID's
¹ --reset-sid-registers         : Reset all SID registers
¹ -flip,    --hotflip-sockets   : (Hot)Flip sockets SocketOne becomes SocketTwo, SocketTwo becomes SocketOne
¹ -sc N,    --set-clock N       : Set and apply USBSID-Pico SID clock speed
                                  0: 1000000 (Default), 1: 985248 (PAL), 2: 1022727 (NTSC),
                                  3: 1023440 (DREAN), 4: 1022730 (NTSC2)
  -lclk N,  --link-clock N      : Link clock to the external clock input, board reboots on change: 1/0
¹ -lc N,    --lock-clockrate N  : Lock and save the clock rate from changing: True (1) False (0)
¹ -tau,     --toggle-audio      : Toggle the mono/stereo audio switch (PCB v1.3+ only!)
¹ -sau,     --set-audio N       : Set and save the mono/stereo audio switch (PCB v1.3+ only!)
                                  0: Mono, 1:Stereo
¹ -lau N,   --lock-audio N      : Lock and the audio switch in it's current state until reboot: True (1) False (0)
¹ -sad N,   --sock-autodetect N : Disable/enable and save the automatic socket change detection on boot (PCBv1.5+ only!)
                                  0: Disabled, 1:Enabled
¹ -pad N,   --preset-detect N   : Disable/enable and save the silent automatic socket detection on preset selection
                                  0: Disabled, 1:Enabled
  -rxring N, --rx-ring N        : Disable/enable and save the USB RX ringbuffer, board reboots on change
                                  0: Disabled, 1:Enabled
¹ -inband N, --in-band N        : Disable/enable in-band config mode, add '-s' to save (firmware 0.9.1+)
                                  0: Disabled (default), 1:Enabled
                                  Off by default, needed for C64 config PRG over SID registers
                                  While on, any SID tune or program can change board config
  Combine:                        `cfg_usbsid -sc 1 -lc 1 -sau 1 -sad 1 -pad 1`
--[NETWORK WIFI/BLUETOOTH]-(ONLY AVAILABLE ON _W PICO'S!)---------------------------------------------------------------
¹ -wifis,   --wifi-status       : Read and print WiFi link / NSD session status and RSSI (and WiFi state / IP if supported)
¹ -rnc,     --read-net-config   : Read and print WiFi/NSD/Bluetooth network config (and IP if supported)
¹ -ssid S,  --wifi-ssid S       : Set the WiFi SSID to S
¹ -psk P,   --wifi-psk P        : Set the WiFi PSK/password to P (write-only, never read back)
¹ -host H,  --wifi-hostname H   : Set the hostname to H (WiFi or USB network)
¹ -wen N,   --wifi-enable N     : Enable (1) or Disable (0) WiFi
¹ -bten N,  --bt-nsd-enable N   : Enable (1) or Disable (0) Bluetooth Network SID Device (SPP transport)
¹ -wapply,  --wifi-apply        : Persist the network config (WiFi/NSD) to flash and apply live
¹ -wforget, --wifi-forget       : Erase stored WiFi credentials and reset network config to defaults
  Combine:                        every option above, `-wapply` last to persist and apply, for example
                                  `cfg_usbsid -ssid NAME -psk PASS -host usbsid -wen 1 -wapply`
--[NETWORK NSD]-(REQUIRES NSD SUPPORT IN THE FIRMWARE)------------------------------------------------------------------
¹ -nsden N, --nsd-enable N      : Enable (1) or Disable (0) Network SID Device (NSD)
¹ -discen N,--disc-enable N     : Enable (1) or Disable (0) UDP discovery, applied live, persisted by -wapply or -unapply
¹ -nsdp N,  --nsd-port N        : Set the Network SID Device port to N
  Persist with `-wapply` (WiFi) or `-unapply` (USB network), for example
                                  `cfg_usbsid -nsden 1 -discen 1 -nsdp 6581 -wapply`
--[NETWORK USB]-(ONLY AVAILABLE ON PICO2 FIRMWARE WITH USB NETWORK SUPPORT!)--------------------------------------------
¹ -unen N,  --usbnet-enable N   : Disable/enable and save the USB network interface, board reboots on change
                                  0: Disabled (default), 1:Enabled
¹ -unipm <server|dhcp|static>,
    --usbnet-ip-mode M          : Set the USB network (NCM) IP mode (or 2/0/1), persisted and applied by -unapply
                                  server (default): board 192.168.65.1/24, serves the USB link only
                                  Every board uses 192.168.65.1: enable it on one board per computer in server mode
                                  dhcp: needs a host bridge from the USB net interface to a LAN
                                  static: needs host routing/proxy ARP or a bridge (set addresses with -unst)
                                  Do not bridge the USB net interface into a LAN while in server mode
¹ -unst I,N,G,
    --usbnet-static I,N,G       : Set the USB network (NCM) static IP, netmask and gateway (dotted, gateway optional),
                                  persisted and applied by -unapply
¹ -unipc,   --usbnet-ipcfg      : Read and print the USB network (NCM) IP mode and stored static IP config
¹ -unapply, --usbnet-apply      : Persist the network config (USB network/NSD) to flash and apply live, same as -wapply
¹ -unforget,--usbnet-forget     : Reset the network config to defaults and persist it, same as -wforget
  Combine:                        `cfg_usbsid -unipm static -unst 192.168.65.2,255.255.255.0 -unapply`
--[PRESETS]-------------------------------------------------------------------------------------------------------------
  -single,  --single-sid        : Socket 1 enabled @ single SID, Socket 2 disabled
  -single2, --single-sid-s2     : Socket 1 disabled, Socket 2 enabled @ single SID
  -dual,    --dual-sid          : Socket 1 enabled @ single SID, Socket 2 enabled @ single SID
  -duals1,  --dual-sid-socket1  : Socket 1 enabled @ dual SID, Socket 2 disabled
  -duals2,  --dual-sid-socket2  : Socket 1 disabled, Socket 2 enabled @ dual SID
  -triple1, --triple-sid1       : Socket 1 enabled @ dual SID, Socket 2 enabled @ single SID
  -triple2, --triple-sid2       : Socket 1 enabled @ single SID, Socket 2 enabled @ dual SID
  -quad,    --quad-sid          : Socket 1 enabled @ dual SID, Socket 2 enabled @ dual SID
  -mirrored,--mirrored-sid      : Socket 1&2 enabled @ single SID, each socket receives the same writes
  -dualmirror                   : Socket 1&2 enabled @ dual SID, each socket receives the same writes
  -dualflipped                  : Socket 1&2 enabled @ single SID, Socket 2 is primary socket
  -quadflipped                  : Socket 1&2 enabled @ dual SID, Socket 2 is primary socket
  -quadmixed                    : Socket 1&2 enabled @ dual SID, Mix up the SID addresses
  (Quad SID only!)                Socket 1 SIDS @ $00 & $40, Socket 2 SIDS @ $20, $60 
  -qflipmixed                   : Socket 1&2 enabled @ dual SID, Socket 2 is primary socket & Mix up the SID addresses
  (Quad SID only!)                Socket 1 SIDS @ $20 & $60, Socket 2 SIDS @ $00, $40 
--[INI FILE CONFIGURATION]----------------------------------------------------------------------------------------------
  -default, --default-ini       : Generate an ini file with default USBSID-Pico config named `USBSID-Pico-cfg.ini`
  -export F,--export-config F   : Read config from USBSID-Pico and export it to provided ini file or default in
                                  current directory when not provided
  -import F,--import-config F   : Read config from provided ini file, write to USBSID-Pico, send save command
                                  and read back config for a visual confirmation
--[MANUAL CONFIGURATION]------------------------------------------------------------------------------------------------
  All the following options require '-w'
  Please do not forget to use '-a' or '-s' after writing config settings manually
  this is required for the settings to have any effect after a change
  -c N,     --sid-clock N       : Change SID clock to
                                  0: 1000000 (Default), 1: 985248 (PAL), 2: 1022727 (NTSC),
                                  3: 1023440 (DREAN), 4: 1022730 (NTSC2)
  -l N,     --lockclockrate N   : Lock the clock rate from changing: True (1) False (0)
  -led N,   --led-enabled N     : LED is Enabled (1) or Disabled (0)
  -lbr N,   --led-breathe N     : LED idle breathing is Enabled (1) or Disabled (0)
  -rgb N,   --rgb-enabled N     : RGBLED is Enabled (1) or Disabled (0)
  -rgbbr N  --rgb-breathe N     : RGBLED idle breathing is Enabled (1) or Disabled (0)
  -rgbsid N,--rgb-sidtouse N    : Set the SID number that RGBLED uses (1, 2, 3 or 4)
  -br N,    --rgb-brightness N  : Set the RGBLED Brightness to N (0 ~ 255)
  -fm N,    --fmopl-enabled N   : FMOpl is Enabled (1) or Disabled (0)
                                  1: use the SID typed FMOpl in board config, sent after other settings,
                                  exit with code 2 and a warning when no SID can hold it. 0: clear FMOpl
  -au ,     --audio-switch N    : Set the mono/stereo audio switch (PCB v1.3+ only!)
                                  0: Mono, 1:Stereo
  -la N,    --lockaudio N       : Lock the audio switch from being changed: True (1) False (0)
  -inband N, --in-band N        : In-band config mode is Enabled (1) or Disabled (0), firmware 0.9.1+
                                  Off by default, needed for C64 config PRG over SID registers
                                  While on, any SID tune or program can change board config
  -sock N,  --socket N          : Configure socket N ~ 1 or 2
  The following options additionally require '-sock N'
  Note that you can only configure 1 socket at a time!
  -en N,    --enabled N         : Socket is Enabled (1) or Disabled (0)
  -ds N,    --dualsid N         : DualSID is On (1) or Off (0)
  -chip N,  --chiptype N        : Set the socket chiptype to:
                                  0: MOS, 1: Unknown, 2: SKPico, 3: ARMSID, 4: ARM2SID
                                  5: FPGASID, 6: RedipSID, 7: PDSID, 8: BackSID, 9: SIDEmu
                                  10: TESID
  -sid1 N,  --sid1type N        : Set the 1st SID type for this socket to:
  -sid2 N,  --sid2type N        : Set the 2nd SID type for this socket to:
                                  0: Unknown, 1: N/A, 2: 8580, 3: 6581, 4: FMOpl
                                  (FMOpl is refused on SID 1 of a SKPico socket)
  -a1 N,    --as-one N          : Socket 2 mirrors socket 1 (Socket 2 setting only!)
                                  Enabled (1) or Disabled (0)
  Combine:                        `cfg_usbsid -w -c 1 -led 1 -rgb 1 -br 64 -a`
                                  `cfg_usbsid -w -sock 1 -en 1 -chip 1 -a`
--[MIDI]----------------------------------------------------------------------------------------------------------------
¹ -mls,     --midi-load-state   : Load the saved MIDI config (channels, patches, arp tables, CC map) from flash
¹ -mss,     --midi-save-state   : Save the current MIDI config to flash
¹ -mrs,     --midi-reset-state  : Reset the MIDI config to defaults and erase all saved MIDI config slots
¹ -mui N [GPIO], --midi-uart-in N [GPIO]: Set MIDI UART in off (0) or on (1), default GPIO 17 (RP2350A only!)
                                  The board saves and reboots when the setting changes
¹ -sapp N,  --set-c64-app N     : Set and save the embedded C64 MIDI app (embedded emulator only!)
                                  0: Cynthcart, 1: SID SYNTH
¹ -startapp [N], --start-c64-app: Start the configured C64 MIDI app (embedded emulator only!)
                                  With N: stop a running app and start app N without saving
¹ -stopapp,    --stop-c64-app   : Stop the configured C64 MIDI app (embedded emulator only!)
¹ -restartapp, --restart-c64-app: Restart the configured C64 MIDI app (embedded emulator only!)
  Combine:                        `cfg_usbsid -startapp 1`
--[OTHER]---------------------------------------------------------------------------------------------------------------
¹ -d,       --debug             : Enable debug prints
  -configr N                    : Read back N bytes from a write config command, use _before_ `-config`
                                  Example: `cfg_usbsid -configr 1 -config CMD`
  -config   --config-command    : Send custom config command, requires followup hex strings
  -command                      : Send arbitrary command in hex, requires followup hex strings
------------------------------------------------------------------------------------------------------------------------
```
