#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The Kerchunk Deck Authors
"""Build the T-Deck's map packs: New Zealand's North and South Islands, or one of them.

The topo maps (the default): LINZ's Topo250 (zoomed out) and Topo50 (zoomed in) from the LINZ Data Service, packed
in 64-colour tiles. The aerial photos (--aerial): LINZ Basemaps' aerial imagery, packed as JPEG tiles. Either keeps
only the islands you ask for (--islands: both, the default, north or south; Stewart Island comes with the South
Island) and writes them where the T-Deck reads them, one file per block of 64 x 64 tiles as each block is done:

    <out>/maps/topo/<z>/<x//64>_<y//64>.tdp     and  <out>/maps/topo/info.txt
    <out>/maps/aerial/<z>/<x//64>_<y//64>.tdp   and  <out>/maps/aerial/info.txt

Point --out at the microSD card (FAT32), or at a folder you copy to the card. Run it on your PC or the Pi:

    pip install requests pillow
    python3 build_mappack.py --out E:\\            (Windows, the card in E:; topo)
    python3 build_mappack.py --aerial --out E:\\   (the aerial photos)
    python3 build_mappack.py --out /media/sd      (Linux / Pi)

The topo maps need a LINZ Data Service API key (data.linz.govt.nz), from LINZ_LDS_KEY or asked for. The aerial
photos need a LINZ Basemaps key (basemaps.linz.govt.nz: a standard key lasts 90 days), from LINZ_BASEMAPS_KEY or
asked for; a pasted Basemaps tile link works too. Keys are never written to any file. Downloaded tiles are kept in
--cache, so a stopped run carries on where it left off. A standard Basemaps key allows 1,000,000 tiles a month, so
an aerial run stops at --max-fetch (950,000) tiles asked for: run it again the next month and it carries on.
LINZ data is CC BY 4.0: the T-Deck's map shows "LINZ CC BY 4.0".

--synthetic makes a small fake pack (no download) for testing the firmware and the format.
"""
import argparse
import getpass
import io
import math
import os
import random
import re
import struct
import sys
import time
import zlib
from concurrent.futures import ThreadPoolExecutor

try:
    from PIL import Image, ImageDraw
except ImportError:
    sys.exit("This needs Pillow: pip install pillow")

LAYER_TOPO50 = 50767
LAYER_TOPO250 = 50798
URL = "https://tiles-{s}.data-cdn.linz.govt.nz/services;key={key}/tiles/v4/layer={layer}/EPSG:3857/{z}/{x}/{y}.png"
AERIAL = "aerial"
BASEMAPS_URL = "https://basemaps.linz.govt.nz/v1/tiles/aerial/3857/{z}/{x}/{y}.{fmt}?api={key}"
SEA = (206, 228, 242)
AERIAL_SEA = (36, 60, 84)  # where a photo tile has no imagery (the T-Deck's aerial sea, scr_map.c)
FMT_PALETTE, FMT_JPEG = 0, 1  # the tiles' format, in each file's header (main/tiles.c)
BLOCK = 64
BBOX = None  # (lon0, lat0, lon1, lat1): only this part (--bbox)

# The North Island and its islands, generously; the line through Cook Strait is the South Island's edge too
NORTH_ISLAND = [
    (172.3, -34.0), (179.2, -34.0), (179.2, -42.0), (175.0, -42.0), (174.75, -41.45), (174.45, -41.25),
    (174.3, -40.75), (174.2, -40.2), (172.0, -40.0), (172.0, -34.0),
]
# The South Island, Stewart Island and their islands, generously: Cook Strait's line, then down the east coast
# (Kaikoura, Banks Peninsula, Otago), round Stewart Island and up the west coast past Fiordland to Farewell Spit
SOUTH_ISLAND = [
    (172.0, -40.0), (174.2, -40.2), (174.3, -40.75), (174.45, -41.25), (174.75, -41.45), (175.0, -42.0),
    (174.6, -42.4), (173.8, -43.4), (173.6, -44.0), (171.6, -45.5), (171.2, -46.0), (169.9, -46.8), (168.6, -47.5),
    (167.2, -47.5), (166.1, -46.4), (166.1, -45.2), (167.6, -43.9), (169.8, -42.6), (170.7, -41.8), (171.4, -40.8),
]
ISLANDS = {
    "both": ([NORTH_ISLAND, SOUTH_ISLAND], "Both islands"),
    "north": ([NORTH_ISLAND], "North Island"),
    "south": ([SOUTH_ISLAND], "South Island"),
}
AREA = ISLANDS["both"][0]  # the outlines a tile has to touch (--islands)


def lonlat_to_tile(lon, lat, z):
    n = 2 ** z
    x = (lon + 180.0) / 360.0 * n
    la = math.radians(lat)
    y = (1.0 - math.log(math.tan(la) + 1.0 / math.cos(la)) / math.pi) / 2.0 * n
    return x, y


def tile_center(x, y, z):
    n = 2 ** z
    lon = (x + 0.5) / n * 360.0 - 180.0
    lat = math.degrees(math.atan(math.sinh(math.pi * (1 - 2 * (y + 0.5) / n))))
    return lon, lat


def in_poly(lon, lat, poly):
    inside = False
    j = len(poly) - 1
    for i in range(len(poly)):
        xi, yi = poly[i]
        xj, yj = poly[j]
        if (yi > lat) != (yj > lat) and lon < (xj - xi) * (lat - yi) / (yj - yi) + xi:
            inside = not inside
        j = i
    return inside


def tile_touches_area(x, y, z):
    # the middle or any corner inside the area
    n = 2 ** z
    if BBOX:
        lon0 = x / n * 360.0 - 180.0
        lon1 = (x + 1) / n * 360.0 - 180.0
        lat0 = math.degrees(math.atan(math.sinh(math.pi * (1 - 2 * (y + 1) / n))))
        lat1 = math.degrees(math.atan(math.sinh(math.pi * (1 - 2 * y / n))))
        if lon1 < BBOX[0] or lon0 > BBOX[2] or lat1 < BBOX[1] or lat0 > BBOX[3]:
            return False
    pts = [tile_center(x, y, z)]
    for dx in (0, 1):
        for dy in (0, 1):
            lon = (x + dx) / n * 360.0 - 180.0
            lat = math.degrees(math.atan(math.sinh(math.pi * (1 - 2 * (y + dy) / n))))
            pts.append((lon, lat))
    return any(in_poly(lo, la, poly) for lo, la in pts for poly in AREA)


def start_tiles(z):
    lons = [p[0] for poly in AREA for p in poly]
    lats = [p[1] for poly in AREA for p in poly]
    x0, y0 = lonlat_to_tile(min(lons), max(lats), z)
    x1, y1 = lonlat_to_tile(max(lons), min(lats), z)
    for y in range(int(y0), int(y1) + 1):
        for x in range(int(x0), int(x1) + 1):
            if tile_touches_area(x, y, z):
                yield x, y


def encode_tile(img, colors):
    """A tile as the T-Deck reads it: palette count, RGB565 palette, zlib of the 256x256 palette indices."""
    rgba = img.convert("RGBA")
    bg = Image.new("RGBA", rgba.size, SEA + (255,))
    rgb = Image.alpha_composite(bg, rgba).convert("RGB")
    if rgb.size != (256, 256):
        rgb = rgb.resize((256, 256))
    q = rgb.quantize(colors=colors, method=Image.Quantize.MEDIANCUT, dither=Image.Dither.NONE)
    pal = q.getpalette()[: 3 * colors]
    used = q.getextrema()[1] + 1  # the highest palette index in use
    out = bytearray([used & 0xFF])
    for i in range(used):
        r, g, b = pal[3 * i: 3 * i + 3]
        out += struct.pack("<H", ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3))
    out += zlib.compress(q.tobytes(), 9)
    return bytes(out)


def encode_jpeg(img, quality):
    """A photo tile as the T-Deck reads it: a baseline JPEG, 256 x 256, the dark sea where there's no imagery."""
    rgba = img.convert("RGBA")
    bg = Image.new("RGBA", rgba.size, AERIAL_SEA + (255,))
    rgb = Image.alpha_composite(bg, rgba).convert("RGB")
    if rgb.size != (256, 256):
        rgb = rgb.resize((256, 256))
    out = io.BytesIO()
    rgb.save(out, "JPEG", quality=quality, optimize=True, progressive=False, subsampling="4:2:0")
    return out.getvalue()


def is_empty(img):
    rgba = img.convert("RGBA")
    lo, hi = rgba.getextrema()[3]
    if hi == 0:
        return True  # all transparent: no map here
    ex = rgba.convert("RGB").getextrema()
    return all(a == b for a, b in ex)  # one flat colour


class FetchLimit(Exception):
    """--max-fetch reached"""


class Fetcher:
    def __init__(self, key, cache, rate, synthetic, limit=0, aerial_fmt="webp"):
        self.key = key
        self.cache = cache
        self.rate = rate
        self.synthetic = synthetic
        self.limit = limit  # tiles to ask LINZ for in this run (0: no limit); the cache doesn't count
        self.aerial_fmt = aerial_fmt
        self.fetched = 0
        self.last = 0.0
        self.session = None
        if not synthetic:
            import requests
            self.session = requests.Session()
            self.session.headers["User-Agent"] = "kerchunk-deck-mappack/1"

    def where(self, layer, z, x, y):
        """The tile's URL and its place in the cache"""
        if layer == AERIAL:
            f = self.aerial_fmt
            return (BASEMAPS_URL.format(z=z, x=x, y=y, fmt=f, key=self.key),
                    os.path.join(self.cache, "aerial-" + f, str(z), str(x), "%d.%s" % (y, f)))
        return (URL.format(s="abcd"[(x + y) % 4], key=self.key, layer=layer, z=z, x=x, y=y),
                os.path.join(self.cache, str(layer), str(z), str(x), f"{y}.png"))

    def get(self, layer, z, x, y):
        if self.synthetic:
            return synthetic_photo(z, x, y) if layer == AERIAL else synthetic_tile(z, x, y)
        url, path = self.where(layer, z, x, y)
        if os.path.exists(path):
            with open(path, "rb") as f:
                data = f.read()
            return Image.open(io.BytesIO(data)) if data else None
        if self.limit and self.fetched >= self.limit:
            raise FetchLimit()
        wait = self.last + 1.0 / self.rate - time.time()
        if wait > 0:
            time.sleep(wait)
        self.last = time.time()
        self.fetched += 1
        for attempt in range(5):
            try:
                r = self.session.get(url, timeout=30)
                if r.status_code == 200:
                    data = r.content
                    break
                if r.status_code in (204, 404):
                    data = b""
                    break
                if layer == AERIAL and r.status_code in (400, 401, 403):
                    sys.exit("LINZ Basemaps refused the key (HTTP %d). A standard key lasts 90 days: get a new one "
                             "at basemaps.linz.govt.nz." % r.status_code)
                if r.status_code in (401, 403):
                    sys.exit("LINZ refused the key (HTTP %d). Check LINZ_LDS_KEY." % r.status_code)
                if r.status_code == 429:  # too fast for LINZ: wait a minute
                    print("  LINZ asked to slow down: waiting a minute")
                    time.sleep(60)
                    continue
            except Exception as e:  # network trouble: try again
                print("  retry %s/%s/%s: %s" % (z, x, y, e))
            time.sleep(2 ** attempt)
        else:
            return None
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "wb") as f:
            f.write(data)
        return Image.open(io.BytesIO(data)) if data else None


def synthetic_tile(z, x, y):
    """A topo-looking test tile: land colour by a fake terrain, contour lines, a track, sea outside the islands"""
    lon, lat = tile_center(x, y, z)
    if not any(in_poly(lon, lat, poly) for poly in AREA):
        return None
    img = Image.new("RGB", (256, 256), (235, 238, 222))
    d = ImageDraw.Draw(img)
    n = 2 ** z
    for py in range(0, 256, 4):
        for px in range(0, 256, 4):
            gx = (x + px / 256) / n * 360
            gy = (y + py / 256) / n * 360
            h = math.sin(gx * 40) * math.cos(gy * 37) + 0.5 * math.sin(gx * 113 + gy * 71)
            if h > 0.6:
                d.rectangle([px, py, px + 3, py + 3], fill=(190, 222, 170))
    for k in range(0, 256, 24):
        d.arc([k - 60, k - 40, k + 200, k + 160], 0, 300, fill=(184, 120, 70), width=1)
    d.line([(0, 128), (256, 100)], fill=(0, 0, 0), width=2)
    d.text((8, 8), "%d/%d/%d" % (z, x, y), fill=(20, 20, 120))
    return img


def synthetic_photo(z, x, y):
    """A photo-looking test tile: paddocks and bush, speckle, a river; nothing outside the islands"""
    lon, lat = tile_center(x, y, z)
    if not any(in_poly(lon, lat, poly) for poly in AREA):
        return None
    img = Image.new("RGB", (256, 256))
    d = ImageDraw.Draw(img)
    colours = [(86, 120, 60), (52, 78, 42), (140, 150, 92), (118, 106, 78)]
    for py in range(0, 256, 32):
        for px in range(0, 256, 32):
            h = ((x * 8 + px // 32) * 73856093 ^ (y * 8 + py // 32) * 19349663 ^ z * 83492791) & 0xFFFF
            d.rectangle([px, py, px + 31, py + 31], fill=colours[h % 4])
    rnd = random.Random((z * 1000003 + x) * 1000003 + y)
    for _ in range(500):
        px, py, v = rnd.randrange(256), rnd.randrange(256), rnd.randrange(-30, 30)
        d.rectangle([px, py, px + 2, py + 2], fill=(60 + v, 90 + v, 50 + v))
    d.line([(0, 150), (256, 96)], fill=(64, 96, 118), width=5)
    d.text((8, 8), "%d/%d/%d" % (z, x, y), fill=(255, 255, 255))
    return img


def write_block(zdir, z, cx, cy, items, fmt):
    """One file: block (cx, cy)'s tiles, items {(x, y): bytes}. Written beside the old one, then put in its place."""
    index = bytearray(BLOCK * BLOCK * 8)
    body = bytearray()
    base = 32 + len(index)
    for (x, y), data in sorted(items.items(), key=lambda t: (t[0][1], t[0][0])):
        e = ((y % BLOCK) * BLOCK + (x % BLOCK)) * 8
        struct.pack_into("<II", index, e, base + len(body), len(data))
        body += data
    hdr = b"TDPK" + struct.pack("<HBBII", 1, z, fmt, cx, cy)
    hdr += bytes(32 - len(hdr))
    path = os.path.join(zdir, "%d_%d.tdp" % (cx, cy))
    with open(path + ".part", "wb") as f:
        f.write(hdr + index + body)
    os.replace(path + ".part", path)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--out", required=True, help="the microSD card's root, or a folder to copy to it")
    ap.add_argument("--min-zoom", type=int, default=8)
    ap.add_argument("--max-zoom", type=int, default=15, help="15 is Topo50 at about 3.8 m a pixel (the default)")
    ap.add_argument("--topo50-from", type=int, default=13, help="the first zoom drawn from Topo50 (Topo250 below)")
    ap.add_argument("--cache", default=os.path.join(os.path.expanduser("~"), ".tdeck-tiles"))
    ap.add_argument("--rate", type=float, default=8.0, help="tile requests a second (be kind to LINZ)")
    ap.add_argument("--colors", type=int, default=64)
    ap.add_argument("--workers", type=int, default=4, help="threads packing tiles")
    ap.add_argument("--synthetic", action="store_true", help="fake tiles, no download (for testing)")
    ap.add_argument("--aerial", action="store_true", help="the aerial photos (LINZ Basemaps) instead of the topo maps")
    ap.add_argument("--quality", type=int, default=75, help="the aerial photos' JPEG quality")
    ap.add_argument("--max-fetch", type=int, default=None,
                    help="stop after asking LINZ for this many tiles (aerial: 950000, under a standard key's "
                         "1,000,000 a month; topo: no limit; 0: no limit)")
    ap.add_argument("--islands", choices=sorted(ISLANDS), default="both",
                    help="both (the default), north or south; Stewart Island comes with the South Island")
    ap.add_argument("--bbox", help="only lon0,lat0,lon1,lat1 (a smaller pack, or a test)")
    a = ap.parse_args()
    global BBOX, AREA
    AREA, islands = ISLANDS[a.islands]
    if a.bbox:
        BBOX = tuple(float(v) for v in a.bbox.split(","))

    key = None
    if not a.synthetic and a.aerial:
        key = os.environ.get("LINZ_BASEMAPS_KEY") or getpass.getpass(
            "LINZ Basemaps API key, or a tile link with it in (not saved): ")
        m = re.search(r"[?&]api=([^&\s]+)", key or "")
        key = m.group(1) if m else (key or "").strip()
        if not key:
            sys.exit("A LINZ Basemaps key is needed (basemaps.linz.govt.nz)")
    elif not a.synthetic:
        key = os.environ.get("LINZ_LDS_KEY") or getpass.getpass("LINZ Data Service API key (not saved): ")
        if not key:
            sys.exit("A LINZ Data Service key is needed (data.linz.govt.nz, My Account, API keys)")
    limit = a.max_fetch if a.max_fetch is not None else (950000 if a.aerial else 0)
    try:
        from PIL import features
        aerial_fmt = "webp" if features.check("webp") else "jpeg"
    except Exception:
        aerial_fmt = "jpeg"
    fetch = Fetcher(key, a.cache, a.rate, a.synthetic, limit, aerial_fmt)
    outdir = os.path.join(a.out, "maps", AERIAL if a.aerial else "topo")
    os.makedirs(outdir, exist_ok=True)
    fmt = FMT_JPEG if a.aerial else FMT_PALETTE

    def encode(img):
        return encode_jpeg(img, a.quality) if a.aerial else encode_tile(img, a.colors)

    have = None  # the tiles with map in them at the zoom before: only their children are fetched
    total_bytes = 0
    started = time.time()
    try:
        with ThreadPoolExecutor(max_workers=a.workers) as pool:
            for z in range(a.min_zoom, a.max_zoom + 1):
                if a.aerial:
                    layer, name = AERIAL, "aerial photos"
                elif z >= a.topo50_from:
                    layer, name = LAYER_TOPO50, "Topo50"
                else:
                    layer, name = LAYER_TOPO250, "Topo250"
                if have is None:
                    todo = list(start_tiles(z))
                else:
                    todo = [(2 * x + dx, 2 * y + dy) for (x, y) in have for dx in (0, 1) for dy in (0, 1)
                            if tile_touches_area(2 * x + dx, 2 * y + dy, z)]
                print("zoom %d (%s): %d tiles to look at" % (z, name, len(todo)))
                blocks = {}
                for x, y in todo:
                    blocks.setdefault((x // BLOCK, y // BLOCK), []).append((x, y))
                zdir = os.path.join(outdir, str(z))
                os.makedirs(zdir, exist_ok=True)
                now = set()  # this zoom's tiles with map
                size = files = looked = 0
                for cx, cy in sorted(blocks):
                    # one block at a time, at most a few dozen tiles waiting to be packed: little memory
                    items, waiting = {}, []
                    for x, y in blocks[(cx, cy)]:
                        img = fetch.get(layer, z, x, y)
                        if img is not None and not is_empty(img):
                            waiting.append(((x, y), pool.submit(encode, img)))
                            if len(waiting) >= 8 * a.workers:
                                xy, fut = waiting.pop(0)
                                items[xy] = fut.result()
                        looked += 1
                        if looked % 500 == 0:
                            print("  %d / %d" % (looked, len(todo)))
                    for xy, fut in waiting:
                        items[xy] = fut.result()
                    if items:
                        write_block(zdir, z, cx, cy, items, fmt)
                        files += 1
                        size += sum(len(v) for v in items.values())
                        now.update(items)
                total_bytes += size
                print("  %d tiles with map, %.1f MB, %d files" % (len(now), size / 1e6, files))
                have = now
                if not have:
                    break
    except FetchLimit:
        print("Stopped after asking LINZ for %d tiles (--max-fetch): a standard Basemaps key allows 1,000,000 a "
              "month. The tiles so far are kept: run it again next month and it carries on." % fetch.fetched)
        sys.exit(2)
    with open(os.path.join(outdir, "info.txt"), "w") as f:
        # The first line is what the T-Deck's Settings shows (24 characters)
        f.write("%s %s\n" % ("Part map" if a.bbox else islands, time.strftime("%Y-%m-%d")))
        part = ", part (--bbox %s)" % a.bbox if a.bbox else ""
        if a.aerial:
            f.write("LINZ Basemaps aerial photos, JPEG quality %d%s\n" % (a.quality, part))
            f.write("Sourced from LINZ. CC BY 4.0\n")
            f.write("zoom %d-%d\n" % (a.min_zoom, a.max_zoom))
        else:
            f.write("Topo250 and Topo50%s\n" % part)
            f.write("Sourced from Toitu Te Whenua LINZ, CC BY 4.0\n")
            f.write("zoom %d-%d, Topo50 from %d\n" % (a.min_zoom, a.max_zoom, a.topo50_from))
    print("Done: %.0f MB in %s, %.0f minutes, %d tiles asked of LINZ" %
          (total_bytes / 1e6, outdir, (time.time() - started) / 60, fetch.fetched))


if __name__ == "__main__":
    main()
