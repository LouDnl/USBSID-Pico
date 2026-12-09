# USBSID-Pico commandline send_sid tool

## Help menu (last update to this file was on 20260911)
```shell
❯ send_sid
Please supply atleast 1 option!
*** Usage ***

-help / -h: Show this information
-lb / --list-boards: List every attached board and exit
-b=ID / --board=ID: Use board ID (index from -lb) or serial, default first board

  sidfile.sid: send sidfile.sid to USBSID-Pico to start play
  sidtune.prg: send sidtune.prg to USBSID-Pico to start play (psid64 preferred!)
  -sid -: to read _SID_ file data from stdin instead of sidfile.sid (PRG not supported yet!)
  -app: run a .prg/.p00 as C64 application with Datel MIDI ($DE04-$DE07), SIDs at $D400/20/40/60, no play time limit
        (onboard emulator firmware with application support, older firmware stays silent)
  -t N: provide subtune number together with sid to set subtune (defaults to 1))
  -f: Force play on second SID / socket (depends on USBSID-Pico configuration)
  -stop: stop play
  -next: play next subtune
  -prev: play previous subtune
  --songlengths F:  HVSC Songlengths database, to stop when the song ends.
                    Found by itself in $SONGLENGTHS, ~/Songlengths.md5,
                    HVSCROOT or $HVSC_BASE DOCUMENTS/Songlengths.md5, or $HVSCDB.

Play SID file from local storage
./send_sid /path/to/sidfile.sid -t 1

Play PRG file from local storage
./send_sid /path/to/sidfile.prg

Run a MIDI application, stop with -stop
./send_sid /path/to/application.prg -app

Play SID file directly from internet storage
SID=Wavemode_Mainpart.sid ;\
  curl -sS 'https://deepsid.chordian.net/hvsc/_SID%20Happens/'$SID |\
  ./send_sid -sid -
```
