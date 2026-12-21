#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The Kerchunk Deck Authors
"""Build the T-Deck's topo map pack: New Zealand's North and South Islands, or one of them.

Fetches LINZ's Topo250 (zoomed out) and Topo50 (zoomed in) map tiles from the LINZ Data Service, keeps only the
islands you ask for (--islands: both, the default, north or south; Stewart Island comes with the South Island),
packs them in 64-colour tiles and writes them where the T-Deck reads them:

    <out>/maps/topo/<z>/<x//64>_<y//64>.tdp   and   <out>/maps/topo/info.txt

Point --out at the microSD card (FAT32), or at a folder you copy to the card. Run it on your PC or the Pi:

    pip install requests pillow
    python3 build_mappack.py --out E:\\            (Windows, the card in E:)
    python3 build_mappack.py --out /media/sd      (Linux / Pi)

Your LINZ Data Service API key comes from the LINZ_LDS_KEY environment variable, or the script asks for it. It is
never written to any file. Downloaded tiles are kept in --cache, so a stopped run carries on where it left off.
LINZ data is CC BY 4.0: the T-Deck's map shows "LINZ CC BY 4.0".

--synthetic makes a small fake pack (no download) for testing the firmware and the format.
"""
import argparse
import getpass
import io
import math
import os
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
SEA = (206, 228, 242)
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


def is_empty(img):
    rgba = img.convert("RGBA")
    lo, hi = rgba.getextrema()[3]
    if hi == 0:
        return True  # all transparent: no map here
    ex = rgba.convert("RGB").getextrema()
    return all(a == b for a, b in ex)  # one flat colour


class Fetcher:
    def __init__(self, key, cache, rate, synthetic):
        self.key = key
        self.cache = cache
        self.rate = rate
        self.synthetic = synthetic
        self.last = 0.0
        self.session = None
        if not synthetic:
            import requests
            self.session = requests.Session()
            self.session.headers["User-Agent"] = "kerchunk-deck-mappack/1"

    def get(self, layer, z, x, y):
        if self.synthetic:
            return synthetic_tile(z, x, y)
        path = os.path.join(self.cache, str(layer), str(z), str(x), f"{y}.png")
        if os.path.exists(path):
            with open(path, "rb") as f:
                data = f.read()
            return Image.open(io.BytesIO(data)) if data else None
        wait = self.last + 1.0 / self.rate - time.time()
        if wait > 0:
            time.sleep(wait)
        self.last = time.time()
        url = URL.format(s="abcd"[(x + y) % 4], key=self.key, layer=layer, z=z, x=x, y=y)
        for attempt in range(5):
            try:
                r = self.session.get(url, timeout=30)
                if r.status_code == 200:
                    data = r.content
                    break
                if r.status_code in (204, 404):
                    data = b""
                    break
                if r.status_code in (401, 403):
                    sys.exit("LINZ refused the key (HTTP %d). Check LINZ_LDS_KEY." % r.status_code)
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


def write_blocks(outdir, z, tiles):
    """tiles: {(x, y): bytes}. One file per 64 x 64 block."""
    blocks = {}
    for (x, y), data in tiles.items():
        blocks.setdefault((x // BLOCK, y // BLOCK), {})[(x % BLOCK, y % BLOCK)] = data
    zdir = os.path.join(outdir, str(z))
    os.makedirs(zdir, exist_ok=True)
    for (cx, cy), items in blocks.items():
        index = bytearray(BLOCK * BLOCK * 8)
        body = bytearray()
        base = 32 + len(index)
        for (ix, iy), data in sorted(items.items(), key=lambda t: (t[0][1], t[0][0])):
            e = (iy * BLOCK + ix) * 8
            struct.pack_into("<II", index, e, base + len(body), len(data))
            body += data
        hdr = b"TDPK" + struct.pack("<HBBII", 1, z, 0, cx, cy)
        hdr += bytes(32 - len(hdr))
        with open(os.path.join(zdir, "%d_%d.tdp" % (cx, cy)), "wb") as f:
            f.write(hdr + index + body)
    return len(blocks)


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
    ap.add_argument("--islands", choices=sorted(ISLANDS), default="both",
                    help="both (the default), north or south; Stewart Island comes with the South Island")
    ap.add_argument("--bbox", help="only lon0,lat0,lon1,lat1 (a smaller pack, or a test)")
    a = ap.parse_args()
    global BBOX, AREA
    AREA, islands = ISLANDS[a.islands]
    if a.bbox:
        BBOX = tuple(float(v) for v in a.bbox.split(","))

    key = None
    if not a.synthetic:
        key = os.environ.get("LINZ_LDS_KEY") or getpass.getpass("LINZ Data Service API key (not saved): ")
        if not key:
            sys.exit("A LINZ Data Service key is needed (data.linz.govt.nz, My Account, API keys)")
    fetch = Fetcher(key, a.cache, a.rate, a.synthetic)
    outdir = os.path.join(a.out, "maps", "topo")
    os.makedirs(outdir, exist_ok=True)

    have = None  # the tiles with map in them at the zoom before: only their children are fetched
    total_bytes = 0
    started = time.time()
    with ThreadPoolExecutor(max_workers=a.workers) as pool:
        for z in range(a.min_zoom, a.max_zoom + 1):
            layer = LAYER_TOPO50 if z >= a.topo50_from else LAYER_TOPO250
            if have is None:
                todo = list(start_tiles(z))
            else:
                todo = [(2 * x + dx, 2 * y + dy) for (x, y) in have for dx in (0, 1) for dy in (0, 1)
                        if tile_touches_area(2 * x + dx, 2 * y + dy, z)]
            print("zoom %d (%s): %d tiles to look at" % (z, "Topo50" if layer == LAYER_TOPO50 else "Topo250", len(todo)))
            imgs = {}
            for i, (x, y) in enumerate(todo):
                img = fetch.get(layer, z, x, y)
                if img is not None and not is_empty(img):
                    imgs[(x, y)] = img
                if (i + 1) % 500 == 0:
                    print("  %d / %d" % (i + 1, len(todo)))
            enc = dict(zip(imgs.keys(), pool.map(lambda im: encode_tile(im, a.colors), imgs.values())))
            nb = write_blocks(outdir, z, enc)
            size = sum(len(v) for v in enc.values())
            total_bytes += size
            print("  %d tiles with map, %.1f MB, %d files" % (len(enc), size / 1e6, nb))
            have = set(enc.keys())
            if not have:
                break
    with open(os.path.join(outdir, "info.txt"), "w") as f:
        # The first line is what the T-Deck's Settings shows (24 characters)
        f.write("%s %s\n" % ("Part map" if a.bbox else islands, time.strftime("%Y-%m-%d")))
        f.write("Topo250 and Topo50%s\n" % (", part (--bbox %s)" % a.bbox if a.bbox else ""))
        f.write("Sourced from Toitu Te Whenua LINZ, CC BY 4.0\n")
        f.write("zoom %d-%d, Topo50 from %d\n" % (a.min_zoom, a.max_zoom, a.topo50_from))
    print("Done: %.0f MB in %s, %.0f minutes" % (total_bytes / 1e6, outdir, (time.time() - started) / 60))


if __name__ == "__main__":
    main()
