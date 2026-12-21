<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 The Kerchunk Deck Authors -->
# Topo maps on the T-Deck

The map draws LINZ's Topo50 maps (zoom 13 to 15, about 3.8 m a pixel at the closest) and Topo250 (zoom 8 to 12) for the
North and South Islands (Stewart Island included) from the microSD card. Zooming in past 15 magnifies the Topo50 tiles
twice more.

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
  so the sea is skipped.
- It asks LINZ for 8 tiles a second (`--rate`): both islands are roughly half a million tiles, about a day, and the
  North Island alone most of a night. Downloaded tiles are kept in `~/.tdeck-tiles` (about 20 GB for both islands),
  so a stopped run carries on, a rebuild only fetches what isn't there, and a North Island pack built first is
  reused when you build both.
- Expect roughly 8 to 10 GB on the card for both islands (3 to 4 GB for the North Island): a 16 GB card holds it, a
  32 GB one leaves room. Formatted FAT32.
- `--bbox 175.4,-39.4,175.9,-39.0` builds only part of the island (a quick test, or one trip's area).

## How it is stored

`maps/topo/<zoom>/<x/64>_<y/64>.tdp`: each file holds a block of 64 x 64 Web Mercator tiles, so no file gets near
FAT32's 4 GB limit and the card never holds hundreds of thousands of small files. A file starts with `TDPK`, a
version, the zoom and the block, then 4096 entries (offset, length; length 0 for sea), then the tiles. Each tile is
up to 64 colours (RGB565) and zlib-packed palette indices, which keeps the lines and lettering of a topo map sharp.
`maps/topo/info.txt` says what the pack holds and when it was built (its first line is the Settings row) and
carries LINZ's attribution.

## Licence

Topo50 and Topo250 are Toitu Te Whenua LINZ's, CC BY 4.0; the map screen shows "LINZ CC BY 4.0". Topo50 is a
1:50,000 map: carry a printed map and a compass in the hills.
