<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 The Kerchunk Deck Authors -->
# Maps on the T-Deck: topo and aerial photos

The map draws LINZ's Topo50 maps (zoom 13 to 15, about 3.8 m a pixel at the closest) and Topo250 (zoom 8 to 12) for the
North and South Islands (Stewart Island included) from the microSD card. Zooming in past 15 magnifies the Topo50 tiles
twice more. With the aerial pack on the card too, `a` on the map (or Settings > Map shows) switches between the topo
map and LINZ's aerial photos; where a photo is missing the topo map shows instead. The T-Deck remembers which.

## Build the map pack (once, and again when LINZ updates the maps)

You need a LINZ Data Service API key (free): sign in at data.linz.govt.nz, then My Account > API keys. The script asks
for it each time (or reads `LINZ_LDS_KEY`) and never writes it anywhere, so it stays out of the repository.

On the PC (Windows, with Python 3) or the Pi:

```
pip install requests pillow
python3 tools/mappack/build_mappack.py --out E:\
```

`--out` is the card's root (FAT32), or a folder you copy to the card afterwards. The pack goes in `maps/topo/`. It
builds both islands; `--islands north` or `--islands south` builds one.

- It fetches only tiles that have map in them: each zoom looks only under the tiles that had map at the zoom before,
  so sea with no map is skipped. Where Topo50 takes over (zoom 13) it looks at every tile of the islands' outline
  instead, about 17,000 more for both islands: an island or a rock in the ocean that the zoomed-out map (Topo250)
  leaves out is on Topo50 all the same, and is found. (It asks for the tile farthest out first; if LINZ won't
  answer for that one, the run says so and looks only under Topo250's tiles, as versions before 4 did.)
- It asks LINZ for no more than 8 tiles a second (`--rate`), with several on their way at once (`--workers`, 8), so
  a slow tile doesn't hold the others up. LINZ's servers keep a tile ready only once someone has asked for it, so
  seldom-viewed back country comes slower than the towns. Both islands are roughly half a million tiles, about a
  day, and the North Island alone most of a night. LINZ gives no figure for this service's limit and calls it best
  suited to small and medium use: 8 a second is this script's choice, not LINZ's, so raise it with care.
- Downloaded tiles are kept in `~/.tdeck-tiles` (`--cache`; about 20 GB for both islands), so a rebuild only
  fetches what isn't there, and a North Island pack built first is reused when you build both.
- Expect roughly 8 to 10 GB on the card for both islands (3 to 4 GB for the North Island): a 16 GB card holds it, a
  32 GB one leaves room. Formatted FAT32.
- `--bbox 175.4,-39.4,175.9,-39.0` builds only part of the island (a quick test, or one trip's area).
- It packs and writes one block of tiles at a time, so it needs little memory.

## Stopping, starting again, and trouble

Stop it whenever you like (Ctrl+C) and run the same command again: every downloaded tile is on the PC and is never
asked for twice, and the blocks already finished on the card are passed over, so it is back where it stopped in
seconds. The lines it prints say where each zoom's tiles came from (already on the card, from the PC, downloaded)
and about how long the zoom has to go. It keeps a Windows PC awake while it runs, and a click in its window, which
makes Windows hold a program's output, doesn't hold up the download.

- A LINZ server that doesn't answer is left alone for a minute (longer if it goes on) while the other three carry
  on. If nothing answers at all, LINZ or the internet is down: it waits, looks again every so often, and carries
  on when it's back. "Too many requests" is waited out, and then it asks a little slower.
- A tile that won't come is tried five times, again at the end of its block, and after that by the next run. The
  last lines say if any are missing ("3 tiles wouldn't come"): the map works with those squares empty, and
  running the same command again asks only for them. "Nothing there" is only believed when LINZ says it twice.
- A tile that arrives damaged is never kept, and a kept one that turns out damaged (a full disk, a crash) is
  fetched again.
- A write the card doesn't take is tried five times over about half a minute. A card that goes on refusing (it
  came out, it's full, its file system is damaged) doesn't stop the download, which is the slow part: the script
  says what the computer reported, carries on, tries the card again every ten minutes, and its last lines say how
  many files aren't on the card. Running the same command again writes them from the tiles on the PC without
  asking LINZ for anything. A card that keeps failing can be left out of it altogether: `--out` a folder on the
  PC, and copy its `maps` folder to the card afterwards.
- `--verify`, added to the same command, also reads back every finished block on the card against the checksum in
  its header and makes a damaged one again (from the tiles on the PC: it downloads nothing it already has).
- A wrong or expired key is said before anything is asked for or kept.

`python3 tools/mappack/test_build_mappack.py` puts the script through all of this against a pretend LINZ on your
own computer (no real request is made).

## Build the aerial photos (as well, if you like)

Build the topo maps first: the photos keep to where the finished topo map on the card has something. LINZ's
imagery covers the sea around the islands as well as the land, and the sea is most of the tiles inside the islands'
outlines (three in four for the North Island). The topo pack has a tile wherever Topo50 draws anything, so its
tiles at zoom 13 (3.8 km squares) are the land, the coast, the islands, and the rocks, reefs and whatever else is
marked in the water; the photos are fetched under those, at every zoom, and open ocean with nothing on the map is
left out. (Where Topo50's grid lines run over the sea of a map sheet, that sea counts as map and its photos are
kept too.) `--with-sea` takes the photos for the whole outline all the same. The topo map has to be a finished one
(the run said Done) for the islands the photos are of: without it in `--out`, a whole-island photo run says so and
doesn't start, since half a topo map would quietly make half a photo map. A topo map made by a builder before
version 4 may lack an island or rock that Topo250 leaves out: the photo run says so, and running the topo command
again first finds them (it asks LINZ only for the tiles not looked at before).

The photos come from LINZ Basemaps, with a Basemaps API key (free; a different key from the topo one). A standard
key needs no sign-up: open basemaps.linz.govt.nz, and the key is the `api=` part of any tile link it gives you (the
script takes the whole link too). It lasts 90 days, then the site gives you a new one. A developer key (ask
basemaps@linz.govt.nz) doesn't expire and has no monthly limit.

```
python3 tools/mappack/build_mappack.py --aerial --out E:\
```

- The pack goes in `maps/aerial/`, beside the topo maps, with the same islands (`--islands`) and zooms (8 to 15).
- A standard key allows 1,000 tiles a minute and 1,000,000 a month. The script asks for no more than 12 a second
  (`--rate`), 720 a minute. Both islands to zoom 15 are roughly 450,000 tiles, about 11 hours, so they fit a
  month. It stops once LINZ has been asked 950,000 times in the calendar month (`--max-fetch`, 0 for no limit with
  a developer key): the count is kept beside the downloaded tiles (`basemaps-asked.txt`) and holds over every run
  from this computer, so starting it again the same month asks for nothing more. Run it again the next month and
  it carries on (for the count a month begins when it has in UTC as well: in New Zealand, the afternoon of the
  1st). One photo download at a time: both limits are the key's.
- Expect roughly 8 GB on the card for both islands (about 3 GB for the North Island): with the topo maps, a 32 GB
  card. The tiles are JPEG (`--quality`, 75 by default); downloaded ones are kept in `~/.tdeck-tiles`
  (roughly 10 GB more).
- Zoom 16 (about 1.9 m a pixel) is roughly four times zoom 15's tiles and space: `--max-zoom 16`. The North
  Island's zoom 16 alone is somewhere between 550,000 and 800,000 tiles (13 to 19 hours, 10 GB or so), depending on
  how much sea the topo map's tiles take in; both islands take two months on a standard key. Each zoom's first
  line says how many tiles it is before any are fetched. Past the closest zoom it has, the T-Deck magnifies the
  photos, as it does the topo maps.
- A zoom is made in a folder named `<zoom>.part`, which the T-Deck doesn't look in, and gets its name when it's
  all there (the topo maps' too). So a run that stops partway, as a photo run does at the month's allowance,
  leaves a card that works: the T-Deck finds whole zooms only and enlarges the closest one it has. If a folder
  can't be renamed (something has it open), the run says so, and running it again names it.

## How it is stored

`maps/topo/<zoom>/<x/64>_<y/64>.tdp` (and `maps/aerial/...`; `<zoom>.part` while that zoom is being made): each
file holds a block of 64 x 64 Web Mercator tiles, so no file gets near FAT32's 4 GB limit and the card never holds
hundreds of thousands of small files. A file
starts with a 32-byte header: `TDPK`, a version, the zoom, the tiles' format and the block, then (for the builder,
the T-Deck doesn't read them) the builder's mark of a finished block at byte 16, a CRC-32 of everything after the
header at 24 and the number of tiles at 28. The mark is a hash of what the block was made from: the map, how it's
packed and every tile looked at for it; all zeros means a tile wouldn't come and the block isn't finished. Then
4096 entries (offset, length; length 0 for sea), then the tiles, in the entries' order. A topo tile (format 0) is
up to 64 colours (RGB565) and zlib-packed palette indices, which keeps the lines and lettering of a topo map
sharp; a photo tile (format 1) is a baseline JPEG, which the T-Deck decodes with ChaN's TJpgDec
(`components/tjpgd`). `info.txt` in each pack says what it holds and when it was built (its first line is the
Settings row) and carries LINZ's attribution.

## Licence

Topo50 and Topo250 are Toitu Te Whenua LINZ's, CC BY 4.0; the map screen shows "LINZ CC BY 4.0". The aerial
imagery isn't LINZ's own copyright: it is open data LINZ publishes under CC BY 4.0, credited as LINZ asks, "Sourced
from LINZ. CC BY 4.0", which the map shows over the photos. Topo50 is a 1:50,000 map: carry a printed map and a
compass in the hills.
