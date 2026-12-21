<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 The Kerchunk Deck Authors -->
# Kerchunk on the LilyGO T-Beam 1W (433 MHz)

A simple build for the T-Beam 1W: the same radio link as the T-Deck (the speed header and automatic levels, the
shared level with DM-32UVs), APRS messages and position beacons, stations heard and navigation, on the T-Beam's
128 x 64 screen and two buttons. **Not yet run on a T-Beam:** it builds without warnings, and every screen has been
drawn and driven button by button on a computer (`make -C host tbeam-shots`).

## What it leaves off

It has no keyboard, so the T-Deck's typing-heavy parts stay on the T-Deck:

- **Ballistics**, and with it the Bluetooth devices (Kestrel DROP, chronographs, rangefinder) and the Weather page.
- **Topo maps.** The map is breadcrumbs: your track, waypoints, where you are, the way to where you're going and
  the stations heard. No microSD card needed.
- **Typing messages.** You read them and reply from eight set replies (yours to change), or a character at a time.
- **Courses and waypoint names.** Waypoints are numbered as you mark them; go to one, to a station, back to the
  start, or TracBack along the track.
- Night colours, the keyboard light, the band setting and the speaker (the LED blinks instead).

## Buttons

| | Pressed | Held (0.6 s) |
|---|---|---|
| **IO17** | next: page, row, more | OK: open, choose, the page's own thing |
| **BOOT** | back: the page or row before, less | back out; from any page, Home |

On a page, holding IO17 does the page's own thing: **Home** the menu, **Map** the next zoom (auto, then 100 m to
50 km across, then auto again), **Pointer** go to, **Messages** and **Stations** the whole list. When the screen has
gone dark, the first press only wakes it.

The slide switch on the left edge, just below the USB-C socket, turns the T-Beam on (towards the antenna) and off.
It disconnects the battery, so with a USB cable plugged in the T-Beam stays on either way. **RST** restarts it.

## Pages

| | |
|---|---|
| Home | callsign, time, frequency and power, GPS, who was heard last, new messages |
| Map | north up: the track, waypoints (squares), the target (a diamond, with a dotted line to it), stations heard (x), you (an arrow when moving, a ring standing still); auto fits it all on |
| Pointer | the arrow, distance and bearing to where you're going, the speed and time to it; with nowhere to go, the trip so far and the sunset |
| Messages | the newest message; hold IO17 for all of them, new ones, replies and deleting |
| Stations | the station heard last, its distance and bearing; hold IO17 for the list: go to it, message it, details |

The menu (from Home): Mark waypoint, Go to, Send position, New message, Record track, **Wi-Fi settings**, Radio,
Screen, Replies, Track and waypoints, Trip computer, About.

## Settings

Every setting can be changed with the buttons (Menu > Radio, Screen, Replies, Track). Numbers are set a digit at a
time: IO17 and BOOT change the digit, holding IO17 moves to the next one (past the last: done), holding BOOT to the
one before (past the first: left as it was). Text goes a character at a time from a strip: IO17 and BOOT move along
it, holding IO17 uses the character, **DEL** takes the last one off, **OK** is done, **aA** switches case.

**The easy way is the Wi-Fi page.** Menu > **Wi-Fi settings** turns the T-Beam's Wi-Fi on and shows its name
(Kerchunk- and your callsign), password (eight digits, made up the first time) and address. Join it from the phone;
the page opens by itself, or go to http://192.168.4.1. It has every setting on the buttons, and the set replies as
eight boxes to type in. **Save** sends them to the T-Beam, which checks them as the buttons do.

The Wi-Fi is off unless that screen is open. Leaving the screen (hold BOOT) turns it off, and it turns itself off
10 minutes after the phone's last request.

## First steps

1. Set your callsign: on the Wi-Fi page, or Menu > Radio > Callsign. It won't send without one.
2. The frequency: 432.650 MHz until you choose (430 to 440 MHz), the same channel as the DM-32UVs' setting for it.
3. Power: 1 W (30 dBm) to start with; 1.6 W (32 dBm) is the most the amplifier gives, 10 mW the least on the list.

## The hardware, and keeping it safe

- **Battery:** a 7.4 V two-cell pack that can deliver 2 A or more. The board doesn't charge it: charge it with a
  charger of its own. USB-C powers the board but isn't a charger.
- **Never transmit without an antenna or a dummy load on it.** A 1 W amplifier into nothing can be damaged.
- **Bench tests next to the T-Deck:** at full power keep them 3 to 4 m apart (or use a dummy load), so the T-Deck's
  receiver isn't overloaded.
- **The amplifier:** the firmware drives the SX1262 at 10 dB less than the output asked for (at most 22 dBm, as
  LilyGO's own firmware does for 32 dBm out), ramps it over 1.7 ms (LilyGO asks for more than 800 us for the
  amplifier to settle), and has the LNA off whenever it transmits.
- **Heat:** the fan runs while it transmits and for 30 s after, and whenever the amplifier is at 45 C or more. At
  70 C it stops transmitting (the status bar says HOT) until it is back down to 60 C; messages wait and go then.
  Nothing stays keyed over 2 minutes, as on every Kerchunk radio.

Pins and parts are in `main/tbeam/hw_tbeam1w.c`, from LilyGO's own board definition.

## Build it

```
idf.py -B build-tbeam1w -D SDKCONFIG=build-tbeam1w/sdkconfig \
       -D "SDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.defaults.tbeam1w" build merge-bin
```

`build-tbeam1w/merged-binary.bin` is the one-file image (GitHub's is `kerchunk-tbeam1w.bin`). Flash it at `0x0` as
the T-Deck's (README.md, Flash it): its port is the USB JTAG/serial debug unit; if it doesn't show, hold BOOT while
you plug the cable in. It uses 8 MB of the flash and keeps its own settings, so it never mixes with a T-Deck's.
