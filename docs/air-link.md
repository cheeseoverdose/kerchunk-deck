<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 The Kerchunk Deck Authors -->
# Kerchunk link: the air protocol

How Kerchunk Deck (the T-Deck) and Tramper Nav Basic (the DM-32UV) share a 70 cm channel, and how two T-Decks pick
their speed. The reference code is `components/tlink` (MIT, plain C, no allocation in `tl_frame` and `tl_smodem`):
`tl_frame.c` is everything a radio needs to be heard and to hear on the shared level, `tl_smodem.c` is the shared
level as 8 kHz audio for radios without an FSK chip (the DM-32UV), and `tl_link.c` is the T-Deck's link state
machine. `host/test_link.c` and `host/test_smodem.c` test them.

## 1. Levels

Every transmission opens with a **header** on the **calling level**. Blocks of data may follow at another level.

| Level | On the air | Data rate | Blocks up to | Needs (estimate) | Who |
|---|---|---|---|---|---|
| 0 Shared | 2-FSK, Manchester, 2000 chips/s, +-4 kHz | 1 kbit/s | 127 bytes | -116 dBm | DM-32UV and T-Deck |
| 1 LoRa 0.3k | LoRa SF9, 20.8 kHz, CR 4/5 | 0.29 kbit/s | 128 | -134 dBm | T-Deck |
| 2 LoRa 0.9k | LoRa SF7, 20.8 kHz, CR 4/5 | 0.9 kbit/s | 255 | -129 dBm | T-Deck |
| 3 LoRa 2.6k | LoRa SF5, 20.8 kHz, CR 4/5 | 2.6 kbit/s | 255 | -124 dBm | T-Deck |
| 4 4.8k | GFSK 4800 bit/s, +-2.4 kHz, BT 0.5 | 4.8 kbit/s | 255 | -116 dBm | T-Deck |
| 5 9.6k | GFSK 9600 bit/s, +-2.4 kHz, BT 0.5 | 9.6 kbit/s | 255 | -113 dBm | T-Deck |
| 6 15k | GFSK 15000 bit/s, +-3.75 kHz, BT 0.5 | 15 kbit/s | 255 | -111 dBm | T-Deck |

The **calling level** is level 0 by default, so DM-32UVs hear every header. A group of T-Decks only can choose level 2
(LoRa SF7) as the calling level for more reach; DM-32UVs then hear nothing. A radio's **top level** is the fastest it
has: 0 for a DM-32UV ("shared level only"), 6 for a T-Deck (or lower if its owner caps it).

Levels 1 to 6 form a ladder, slowest to fastest; a link moves one rung at a time. Level 0 stands for the 4.8k rung
when a T-Deck steps from it.

## 2. The shared level on the air

- 2000 chips a second, 2-level FSK, +-4.0 kHz deviation (3.5 to 4.7 kHz works); a chip of 1 is the upper frequency.
- Manchester: data bit 1 is chips `1 0`, bit 0 is chips `0 1`, most significant bit first. No DC, nothing under
  about 500 Hz, so FM audio paths pass it.
- A packet: preamble (alternating chips, `1 0 1 0 ...`), a 32-chip sync, then the payload's chips.
  - Header: sync = Manchester of `0x2DD4` (chips `0x59A6A665`), payload 24 bytes (48 chip bytes).
  - Block: sync = Manchester of `0x7E19`, payload `blen` bytes (2 x blen chip bytes).
- Preamble: a T-Deck sends 96 chips before a header and 32 before each block. A DM-32UV sends its transmitter's
  lead-in (300 ms, 600 chips, by default) as preamble before the header, then 32 chips before each block.
- The T-Deck's SX1262 hears it as fixed-length GFSK at 2000 bit/s, 14.6 kHz receive bandwidth, the sync matched
  exactly, no chip CRC or whitening; Manchester is undone in software, and a chip pair of `0 0` or `1 1` marks its
  byte as an erasure for the Reed-Solomon.

On the DM-32UV the audio path makes and hears it at 8000 samples a second, 4 per chip (`tl_smodem`):

- Transmit: +-PCM chips smoothed `[1 2 1]/4`; optionally a one-pole 500 Hz de-emphasis ahead of a transmitter with
  pre-emphasis. PCM about 560 gives 4 kHz on the DM-32UV (its notes: 435 gives 3.1 kHz, 725 gives 4.7 kHz).
- Receive: three demodulators side by side, as the DM-32UV's APRS receive does: the audio as received, two
  first-order high passes at 600 Hz, and a 4th-order Butterworth high pass at 600 Hz (against the 320-400 Hz hum its
  notes measured up to 1 dB under the tones). Each tracks the chip timing from zero crossings and hunts either sync in
  either polarity with up to 2 chips wrong; the first copy that decodes is used.
- Simulated through an FM receiver's audio (hum, emphasis, noise, frequency offset) it decodes 20 of 20 bursts at
  15 dB SNR with hum 10 dB under the signal and 20 of 20 at 25 dB with hum 1 dB under; the other way the SX1262 model
  sees no chip errors even through uncompensated pre-emphasis. Bench tests set the real numbers.

## 3. The header (24 bytes)

16 bytes of information then 8 bytes of Reed-Solomon parity (section 6), so a header survives 4 bad bytes, or 8
erased ones.

| Byte | DATA and UI | ACK |
|---|---|---|
| 0 | `0x40 + kind`: 1 DATA (blocks follow, acknowledge them), 2 UI (blocks follow, no acknowledgement), 3 ACK | same |
| 1-5 | source callsign | the acknowledging station |
| 6-10 | destination callsign (`QST`: everyone) | the station acknowledged |
| 11 | low nibble: the blocks' level; high nibble: the sender's top level | low: the **next level** it asks for; high: its top level |
| 12 | blocks that follow (0-16), and 3 flag bits (bit 5: sent before) | bitmap of blocks received, low byte |
| 13 | each block's length, bytes before Manchester | bitmap, high byte |
| 14 | burst number | the burst it answers |
| 15 | 0 | the signal it heard, -dBm (0: unknown) |

A callsign is 5 bytes: six characters in 6 bits each (ASCII minus 0x20, spaces after short calls), then the SSID in 4
bits. Callsigns are in plain text on every transmission, which covers station identification.

## 4. Blocks

`[idx | burst<<4] [msg] [type | flags<<4] [offset, 3 bytes] [total, 3 bytes] data... [CRC-16] [padding] [parity]`

- `idx` 0-15: the block's place in the burst (for the ACK bitmap); the burst number's low 4 bits guard against
  confusing two bursts.
- `msg`: the sender's message number; with the source callsign it names the message being put together.
- `type`: 1 an AX.25 frame (APRS, without its FCS), 2 Kerchunk mail, 3 a waypoint, course or track, 4 a file,
  5 long text.
- `offset`, `total`: where the data goes and the message's length; the data length is `min(capacity, total - offset)`.
- CRC-16/CCITT (init 0xFFFF, polynomial 0x1021) over everything before it.
- Parity: 16 bytes of Reed-Solomon on the shared and FSK levels (8 bad bytes, or 16 erased, are put right), 4 on LoRa
  (LoRa has its own coding and CRC).

A block of 127 bytes on the shared level carries 100 bytes of data: one APRS message frame. All blocks of a burst have
the same length; the header gives it.

## 5. A burst, the speed header and the next level

1. **Listen first.** A radio that heard a header keeps off the channel until that burst (and its ACK) is over:
   the header gives the level, the number and length of the blocks, so every radio can work out how long. Then it
   waits a random 20-220 ms, checks the channel's signal, and sends.
2. **Header** on the calling level.
3. **Gap** of 4 ms: the receiver switches to the announced level (about a millisecond on the SX1262).
4. **Blocks**, back to back, at that level; each has its own preamble and sync. A burst is at most 16 blocks and
   9 seconds. Nothing stays keyed for 2 minutes: the T-Deck's radio stops any transmission at 120 s whatever happens.
5. **ACK** (DATA only): 25 ms after the burst, on the calling level, the receiver sends an ACK header: the bitmap of
   blocks that arrived, the signal it heard, and the **next level**, which it chooses:
   - down one rung after two or more lost blocks (or none arriving);
   - up one rung only when the signal is 8 dB over the next rung's need and nothing was lost;
   - down to the fastest rung the signal holds with 3 dB to spare, when it has faded;
   - never above the lower of the two top levels: a DM-32UV is always answered and sent the shared level;
   - for a first contact (the burst came on the shared level) straight to the fastest rung with 8 dB to spare.
   The measured noise, above the thermal floor, raises every rung's need by as much.
6. **No ACK**: the sender tries again a rung lower. After 6 bursts in a row with nothing new acknowledged, the
   message has failed.
7. The next burst carries what was not acknowledged, cut to the new level's block size.

A station's top level rides in every header, so nobody has to say "I'm slow". A station heard for the first time
is sent a short burst (2 blocks) on the calling level, and its ACK sets the level from there.

UI bursts (APRS: positions, messages and their acks, weather) always go on the calling level to everyone, once. APRS
does its own acknowledgement and retries (message numbers, `ack`, up to three retries 30, 60 and 120 s apart), exactly
as on the DM-32UV's APRS channel.

## 6. Reed-Solomon

Over GF(256) with field polynomial 0x11D, generator roots alpha^0 .. alpha^(n-1) (first consecutive root 0), codes
shortened from (255, 255 - n): the data, then n parity bytes. Erasures are positions known to be bad.

## 7. APRS on the link

An APRS frame is an AX.25 UI frame without its FCS (the block's CRC and parity cover it): destination `APZTDK` from a
T-Deck (the DM-32UV keeps its own), the source, no digipeaters, control 0x03, PID 0xF0, then the information field.
Positions, messages and weather are the formats the DM-32UV already sends and parses.

## 8. The DM-32UV's side

Tramper Nav Basic's `kerchunk-link` branch (`CONFIG_KERCHUNK_LINK`, its `docs/spec/kerchunk-link.md`), with the same
`tl_frame`, `tl_rs` and `tl_smodem` files in `core/klink` (only a copyright line differs; change both):

- Tools > APRS > **Kerchunk link** On: APRS works on the link's channel (432.650 MHz until set, typed on the Frequency
  row) instead of 144.575; Off: back to AFSK on APRS's frequency, as it was.
- Transmit: each APRS frame alone in a UI burst on the shared level, from the frame's own source callsign to `QST`,
  top level shared, no digipeater path in the frame; PCM through the board's `tx_pcm_start` (the path APRS's tones and
  SSTV use) after APRS's TX delay as lead-in (300 ms, 600 chips), at 5/4 of APRS's level (4 kHz wanted, PCM about
  558), 25 kHz. A frame of up to 330 bytes is up to 4 blocks; the longest burst is 5.4 s with a 1 s TX delay.
- Receive: on the link's channel the receive path runs `tl_smod_rx` instead of the AFSK decoder; a UI header on the
  shared level opens a burst, its type 1 blocks are put together and handed to APRS as frames off the air. ACKs,
  DATA bursts and other levels are left alone.
- The modem's state is borrowed from the RTOS heap while it sends or listens (about 2 KB each way).
- Host tested both ways through the same radio models as `host/test_smodem.c`, and through the DM-32UV's radio core
  (a beacon out, a T-Deck's message and position in, the ack back). Still for the bench: the deviation, the transmit
  polarity (`invert`), whether its transmitter wants the de-emphasis, the receive path's hum on 70 cm, and the
  carrier against the IC-9700 with its GPS lock (the T-Deck has a frequency trim).
