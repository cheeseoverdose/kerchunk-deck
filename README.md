<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 The Kerchunk Deck Authors -->
# Kerchunk Deck

Firmware for the LilyGO T-Deck and T-Deck Plus (433 MHz): Tramper Nav Basic's navigation and ballistics with full
North Island Topo50 maps, and APRS messaging with DM-32UVs on a shared 70 cm channel. Between T-Decks, a short
**speed header** opens every transmission and the receiving radio picks the speed for the next one, so a link runs
as fast as the signal allows and drops back on its own when it fades.

**Status: first version, not yet run on a T-Deck.** It builds for the ESP32-S3, its radio link, DM-32UV modem and
Bluetooth parsing pass their tests, and every screen has been drawn and checked on a computer. The DM-32UV's side of
the shared level is on Tramper Nav Basic's `kerchunk-link` branch.

**The LilyGO T-Beam 1W (433 MHz)** has a build of its own: the same radio link, messages, stations and navigation on
its 128 x 64 screen and two buttons, with a breadcrumb map in place of the topo maps, set replies in place of typing,
and its settings on the buttons or on a page over its own Wi-Fi. No ballistics or Bluetooth devices on it.
See `docs/tbeam-1w.md`. Not yet run on a T-Beam either.

## What it does

| | |
|---|---|
| Maps | LINZ Topo50 and Topo250 for the whole North Island from the microSD card (`docs/maps.md`); track, waypoints, the way to go, where you are, crosshair panning, scale bar |
| Navigation | the DM-32UV's engine: Record tracks (on at every start, after a reliable lock), track spacing, waypoints (mark, mark at the crosshair, rename, delete, nearest first), courses (make, follow, reverse), Back to start, TracBack, pointer, trip computer with sunrise and sunset, true or magnetic north |
| Messages | APRS messages to and from DM-32UVs and T-Decks: numbers, acks, three retries, inbox and threads, typed on the keyboard |
| Stations | everyone heard with distance and bearing, the heard map, go to a station, message it; DM-32UVs marked as shared-level only |
| Weather | a Kestrel DROP over Bluetooth, else APRS weather stations heard (nearest within 30 km), into Home, the Weather page and the ballistics |
| Ballistics | the DM-32UV's calculator and tables: every calibre and load, the scope list or your own turrets, zero, sight height, powder temperature, weather (live or typed), wind, incline, Coriolis and Eotvos from the GPS latitude, dope chart, 8 saved profiles |
| Bluetooth | Kestrel DROP weather; FX Pocket Pro, V2 and D1 shots into a string with average, SD and spread, its average into the velocity; a rangefinder's range and angle into the calculator, after the T-Deck learns where it sends them (`docs/bluetooth.md`) |
| Radio | the speed header and automatic levels from LoRa SF9 (0.3 kbit/s) to 15 kbit/s FSK; the shared 1 kbit/s level for DM-32UVs; listen before talk; nothing keyed over 2 minutes; frequency, power, calling level, fastest level, frequency trim, position beacons |
| Other | night colours, keyboard light, battery, GPS auto-detect (u-blox M10 or L76K on the Plus) |

Not yet: Kerchunk mail over the link, sending pictures
and files (the link carries them; no screens yet), the range simulator, the elevation page, a phone page over Wi-Fi.
SSTV and DMR can't be done: the T-Deck's radio chip doesn't do FM audio.

## Flash it (Windows, Chrome or Edge)

GitHub builds every push: the newest image is in the repository's **Actions** tab, **Build firmware**, the newest
run, download **kerchunk-deck-firmware** (a zip, signed in to GitHub). `kerchunk-deck.bin` in it is the one to flash.
For the T-Beam 1W it's **kerchunk-tbeam1w-firmware** and `kerchunk-tbeam1w.bin`, flashed the same way
(`docs/tbeam-1w.md`).

1. Plug the T-Deck into the PC by USB-C.
2. Open https://espressif.github.io/esptool-js/ and press **Connect**; pick the T-Deck's port (USB JTAG/serial
   debug unit). If it doesn't appear, hold the trackball pressed in while you plug the cable in (or press the reset
   button on the side), then let go and connect again.
3. Flash address `0x0`, file `kerchunk-deck.bin`, **Program**. Then press reset.

This replaces whatever firmware is on it; LilyGO's or Meshtastic can always be flashed back.

## First steps

1. **Radio > Callsign**: type yours (it's stored on the T-Deck only), and an SSID if you like.
2. **Radio > Board**: 433 MHz for the new T-Deck. Set the other one to its band: it then works on 70 cm only at
   -9 dBm for bench tests (the status bar says BENCH).
3. **Radio > Frequency**: the channel the DM-32UVs use for the T-Deck (432.650 MHz until you choose).
4. Put the map pack on the card (`docs/maps.md`).

Keys: the trackball moves, pressing it is OK, holding it (or `$`) opens a screen's menu; Enter is OK and Backspace
goes back. Map: `i` / `o` zoom, `c` or Space comes back to you, `g` goes to the crosshair, `h` the heard map, Enter
marks a waypoint. Numbers without the Sym key: `w e r s d f z x c` are 1 to 9 and Space is 0.

## Build it

ESP-IDF 5.5 (`idf.py build`; `idf.py merge-bin` makes the one-file image). The T-Beam 1W build puts its own
defaults on top, in a build folder of its own:

```
idf.py -B build-tbeam1w -D SDKCONFIG=build-tbeam1w/sdkconfig \
       -D "SDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.defaults.tbeam1w" build merge-bin
```

The radio link, modem and Bluetooth tests and the screen drawings run on a PC: `make -C host test`,
`make -C host shots` (the T-Deck's; needs zlib and Pillow) and `make -C host tbeam-shots` (the T-Beam's, by pressing
its buttons). GitHub does the same for every push and pull request (`.github/workflows/build.yml`): the host tests
and the T-Beam's screens, then both boards' firmware with ESP-IDF v5.5.7 and no compiler warnings, then each image
and its parts with their SHA-256 sums.

| Folder | |
|---|---|
| `main/` | the firmware: the T-Deck's hardware (`hw_tdeck.c`), SX1262 and the radio task for both boards (`radio.c`), Bluetooth (`bt_*.c`), services, screens |
| `main/tbeam/` | the T-Beam 1W's hardware, OLED drawing, screens, settings and Wi-Fi page |
| `components/tlink/` | the link: frames, speed header, Reed-Solomon, the state machine, the shared level's audio modem (for the DM-32UV too) |
| `components/tnb/` | Tramper Nav Basic's navigation, ballistics, APRS, NMEA and weather modules, unchanged |
| `tools/mappack/` | the map pack builder |
| `docs/` | the air protocol, maps, Bluetooth devices, the T-Beam 1W |
| `host/` | tests and the screen simulator |

MIT licence (`LICENSE`); fonts and map data under their own (`LICENSES/`).
