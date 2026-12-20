<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 The Kerchunk Deck Authors -->
# Bluetooth devices

Home > **Bluetooth** has three devices, each for the ballistic calculator, and **Find devices** to pick them. The
T-Deck only ever reads them: the one thing it writes is the request for a characteristic's notifications, as a
phone app does. A device takes one connection at a time, so close its phone app (or turn the phone's Bluetooth off)
while the T-Deck uses it.

| Device | What the T-Deck does | Into |
|---|---|---|
| Kestrel DROP D3 | connects while **Use it** is on and reads its measurements every 15 s | the weather module, as the DM-32UV's Kestrel bridge does: Home, Weather and the calculator's air (Weather from: Kestrel) |
| FX Pocket Pro | connects while the chronograph **Listen**s (4 hours at most), paired once with its code | the shot string |
| FX Pocket V2 / D1 | never connects: reads its broadcast while listening | the shot string |
| Rangefinder | connects while **Use it** is on, listens to everything it sends; Learn finds the range and angle in it | the calculator's range and incline |

## Kestrel DROP

**Use it** on: the first DROP heard is taken (or pick yours in Find devices). It advertises as `D3 - <serial>` only
while nothing is connected to it, so close Kestrel LiNK. Every 15 s the T-Deck reads the measurement service
(`12630000-cc25-497d-9854-9b6c02c77054`): temperature, humidity, heat index, dew point, station pressure, density
altitude. Each value is a flag byte (0x07 a reading, 0x00 none) and the number, little endian. It turns the reading
into the same `$WIMDA` sentence Kerchunk's `kestrel_bridge.py` sends the DM-32UV, so the weather module treats it
exactly as the radio does: the instrument's reading counts for ten minutes and comes before any APRS station's.
Its settings (`12630100`..) and command channel (`85920000`..) are never touched.

## Chronograph

Ballistics > **from the chronograph**, or Bluetooth > Chronograph. **Listen**, shoot over it, and each shot lands in
the string with a beep. The header has the average, SD (of a sample), spread, low and high; OK on a shot drops it
from the numbers (a cold-bore flyer, a miss), OK again counts it again. **Use the average as velocity** puts it in
the calculator's Velocity, with the temperature it was measured at: the Kestrel's when it has a reading, else the
calculator's. **New string** starts again. Every shot also goes to `chrono_log.csv` on the card (UTC time, fps,
which chronograph).

- **FX Pocket Pro**: service `5445883a-3cab-42e5-b625-ca4e243f5a2c`, characteristic `...5a2d` notifies each shot
  as text, `fps,angle,bc,drag`. The link must be paired: the first time, the T-Deck asks for the 6-digit code on the
  Pro's About screen (or type it beforehand: Chronograph > Pocket Pro's pairing code). The pairing is kept, so it
  asks once.
- **FX Pocket V2 and D1**: manufacturer data under company 0x0059: `0x30`, a length, the firmware, the model (`57 65
  FD CE` V2, `57 65 FD CD` D1), the battery, then the shot counter and the last shot's fps (big endian). A shot is
  the counter moving on; the first count heard isn't one (that shot came before listening).

These are the formats the MIT-licensed Chrono Lite client documents, as Kerchunk's `chrono.py` reads them.

## Rangefinder

Element Optics doesn't publish the TITAN 3K's Bluetooth, so the T-Deck learns it, as Kerchunk's
`rangefinder_explorer.py` does on the Pi, and then keeps reading it from where it found it.

1. Find devices: pick the rangefinder, **Use it as: Rangefinder**. It connects and subscribes to every
   characteristic that notifies or indicates. If it asks to pair, type the code it shows.
2. Rangefinder > **Learn it**, set **It shows** to meters or yards, and put the rangefinder in LOS mode (the
   straight-line distance).
3. Range a target, then **Mark a target**: type the range exactly as it showed (its decimals set how close a match
   must be) and the angle (nothing if it shows none). The T-Deck reads whatever can be read and searches everything
   that came in since the last mark: every byte offset, 8 to 32-bit integers in both byte orders, signed and not,
   packed BCD, 32 and 64-bit floats and numbers in text, scaled by 1 to 1000 (the angle also as degrees + 90, without
   its sign, its cosine or radians; the range in meters or yards).
4. Five or so targets at different distances, some uphill and some down (a level one can't show where the angle
   is). The places that held the numbers every time are what's left; **Use what was found** keeps the best and from
   then on each range it sends goes into the calculator with a beep (Rangefinder > Ranges into the calculator turns
   that off). **Take back the last target** undoes a typo.

Everything that came in during Learn goes to `rangefinder-<date>-<time>.txt` on the card, in the explorer's own
format, so it can be shared and compared with the Pi's.

The explorer's matching is the Pi's, ported: on 400 random payloads it finds exactly the same places
(`host/test_bt.c` has the fixed cases).

## Settings and files

The devices, what was learned and Ranges into the calculator are kept in NVS (`bt`); pairings in NVS too
(NimBLE's store, 4 at most). The shot string is `kerchunk_shots.bin` on the card (or the flash store), and the
logs above. Forget it (each device's page) drops the device and its pairing.
