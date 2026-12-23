#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The Kerchunk Deck Authors
"""The map builder against a pretend LINZ on this computer: tiles that come late, broken or not at all, a server
that stops answering, "too many requests", a refused key, an internet that goes away and comes back, a card that
won't take a write, damaged files, stops and restarts. No real LINZ server is asked for anything.

    python3 tools/mappack/test_build_mappack.py        (needs requests and Pillow, as the builder does)
"""
import calendar
import contextlib
import errno
import http.server
import importlib.util
import io
import os
import shutil
import signal
import struct
import subprocess
import sys
import tempfile
import threading
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
os.environ["NO_PROXY"] = os.environ["no_proxy"] = "127.0.0.1,localhost"
import build_mappack as bm  # noqa: E402
from PIL import Image, features  # noqa: E402

# A second copy for the pretend LINZ: what it has doesn't depend on what the builder under test was asked for
_spec = importlib.util.spec_from_file_location("linz_side", os.path.join(HERE, "build_mappack.py"))
side = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(side)

KEY = "k3yK3Yk3y0123456789abcdef"
LAND = "175.50,-39.26,175.66,-39.14"  # Tongariro: all land, one block a zoom
TWO = "177.10,-38.56,177.28,-38.44"  # two blocks at zoom 13
COAST = "171.93,-37.06,172.10,-36.94"  # across the outline's edge: some tiles have no map
checks = fails = 0
said = []  # everything the builder printed, to look for the key in


def check(ok, what):
    global checks, fails
    checks += 1
    if not ok:
        fails += 1
        print("FAIL: %s" % what)
    return ok


class Linz:
    """The topo servers (/lds/<a-d>/<key>/<layer>/<z>/<x>/<y>.png) and Basemaps (/bm/<z>/<x>/<y>.<fmt>?api=<key>),
    serving the builder's own made-up tiles, with faults to order"""

    def __init__(self):
        self.lock = threading.Lock()
        self.made = {}
        self.reset()
        linz = self

        class Handler(http.server.BaseHTTPRequestHandler):
            protocol_version = "HTTP/1.1"

            def log_message(self, *args):
                pass

            def do_GET(self):
                try:
                    linz.answer(self)
                except OSError:  # the builder gave up waiting and hung up
                    self.close_connection = True

        class Server(http.server.ThreadingHTTPServer):
            daemon_threads = True

            def handle_error(self, request, client_address):
                pass

        self.httpd = Server(("127.0.0.1", 0), Handler)
        self.port = self.httpd.server_address[1]
        threading.Thread(target=self.httpd.serve_forever, daemon=True).start()

    def reset(self, **rules):
        with self.lock:
            self.hits = {}  # (z, x, y) -> times asked
            self.hosts = {}
            self.times = []
            self.total = 0
            self.down_until = 0.0
            self.rules = rules

    def tile(self, kind, z, x, y, layer=None):
        west = x / 2.0 ** z * 360.0 - 180.0  # the tile's west edge
        sea = west >= self.rules.get("sea_east_of", 999) or (
            layer == bm.LAYER_TOPO250 and west >= self.rules.get("sea250_east_of", 999))
        with self.lock:
            if (kind, z, x, y, sea) in self.made:
                return self.made[(kind, z, x, y, sea)]
        b = io.BytesIO()
        if kind == "topo":
            img = side.synthetic_tile(z, x, y)
            if img is None:  # as LINZ does: a see-through tile where there's no map
                img = Image.new("RGBA", (256, 256), (0, 0, 0, 0))
            elif sea:  # open sea on the map (sea250_east_of: on Topo250 only): one flat colour
                img = Image.new("RGB", (256, 256), (206, 228, 242))
            img.save(b, "PNG")
        else:
            img = side.synthetic_photo(z, x, y)
            if img is not None:
                img.save(b, "WEBP", lossless=True)
        body = b.getvalue() or None
        with self.lock:
            self.made[(kind, z, x, y, sea)] = body
        return body

    @staticmethod
    def send(h, status, body=b"", headers=None):
        h.send_response(status)
        if status != 204:
            h.send_header("Content-Length", str(len(body)))
        for k, v in (headers or {}).items():
            h.send_header(k, v)
        h.end_headers()
        if body:
            h.wfile.write(body)

    def answer(self, h):
        path, _, query = h.path.partition("?")
        p = path.strip("/").split("/")
        layer = None
        try:
            if p[0] == "lds":
                kind, host, key, layer = "topo", p[1], p[2], int(p[3])
                z, x, y = int(p[4]), int(p[5]), int(p[6].split(".")[0])
            else:
                kind, host, key = "aerial", None, query.split("api=")[1]
                z, x, y = int(p[1]), int(p[2]), int(p[3].split(".")[0])
        except (IndexError, ValueError):
            return self.send(h, 400)
        r = self.rules
        t = (z, x, y)
        now = time.monotonic()
        with self.lock:
            self.total += 1
            total = self.total
            n = self.hits[t] = self.hits.get(t, 0) + 1
            self.hosts[host] = self.hosts.get(host, 0) + 1
            self.times.append(now)
            if r.get("down_at") == total:
                self.down_until = now + r.get("down_for", 1.0)
            down = now < self.down_until
        if down or r.get("dead"):
            if r.get("down_how") == 503:  # LINZ is there, but its servers are in trouble
                return self.send(h, 503)
            h.close_connection = True  # hang up without a word
            return
        if key != KEY or (r.get("refuse_after") is not None and total > r["refuse_after"]):
            return self.send(h, r.get("refuse_status", 403))
        if host in r.get("slow_hosts", ()):
            time.sleep(r.get("slow", 1.5))
        if total <= r.get("busy_first", 0) or r.get("busy") or total > r.get("busy_after", 1 << 30):
            return self.send(h, 429, headers={"Retry-After": "1"})
        if t in r.get("broken", ()):
            return self.send(h, 500)
        if t in r.get("forbidden", ()):
            return self.send(h, 403)
        if n <= r.get("fail_times", {}).get(t, 0):
            return self.send(h, 503)
        if t in r.get("glitch_404", ()) and n == 1:
            return self.send(h, 404)
        if t in r.get("empty_200", ()) and n == 1:
            return self.send(h, 200)
        body = self.tile(kind, z, x, y, layer)
        if body is None:
            return self.send(h, 204)
        if t in r.get("junk_once", ()) and n == 1:  # half a picture, sent as if it were all of it
            return self.send(h, 200, body[: len(body) // 2])
        if t in r.get("cut_once", ()) and n == 1:  # the connection drops halfway through
            h.send_response(200)
            h.send_header("Content-Length", str(len(body)))
            h.end_headers()
            h.wfile.write(body[: len(body) // 2])
            h.wfile.flush()
            h.close_connection = True
            return
        if r.get("lag"):
            time.sleep(r["lag"])
        self.send(h, 200, body)


LINZ = Linz()


def fast():
    """Point the builder at the pretend LINZ, and shorten every wait"""
    bm.URL = "http://127.0.0.1:%d/lds/{s}/{key}/{layer}/{z}/{x}/{y}.png" % LINZ.port
    bm.BASEMAPS_URL = "http://127.0.0.1:%d/bm/{z}/{x}/{y}.{fmt}?api={key}" % LINZ.port
    bm.TIMEOUT = (2, 0.6)
    bm.BACKOFF = (0.02, 0.02, 0.02, 0.02)
    bm.AGAIN = (0.1, 0.1, 0.1)
    bm.HOST_REST = 0.4
    bm.OUTAGE_WAITS = (0.3, 0.3)
    bm.BUSY_LIMIT = 3
    bm.BUSY_WAIT = (0, 1)
    bm.CARD_WAITS = (0.02, 0.02, 0.02, 0.02)
    bm.CARD_LOOK = 600


def run(*args, key=KEY):
    """The builder, in this process: (exit code, what it printed)"""
    os.environ["LINZ_LDS_KEY"] = os.environ["LINZ_BASEMAPS_KEY"] = key
    out = io.StringIO()
    with contextlib.redirect_stdout(out):
        code = bm.main([str(v) for v in args])
    said.append(out.getvalue())
    return code, out.getvalue()


def blocks(root):
    """{path under root: bytes} of a pack's block files"""
    got = {}
    for d, _, names in os.walk(root):
        for n in names:
            if n.endswith(".tdp"):
                with open(os.path.join(d, n), "rb") as f:
                    got[os.path.relpath(os.path.join(d, n), root).replace(os.sep, "/")] = f.read()
    return got


def same_map(a, b):
    """The same block files with the same tiles (the header's mark apart: it says how a block was made)"""
    A, B = blocks(a), blocks(b)
    return bool(A) and sorted(A) == sorted(B) and all(A[k][:16] == B[k][:16] and A[k][24:] == B[k][24:] for k in A)


def all_signed(root):
    return all(v[16:24] != bm.NOSIG for v in blocks(root).values())


def stamps(root):
    return {k: os.stat(os.path.join(root, k)).st_mtime_ns for k in blocks(root)}


def probe(z):
    x, y = bm.lonlat_to_tile(bm.PROBE[0], bm.PROBE[1], z)
    return (z, int(x), int(y))


def pop_probes(hits):
    """Take the test tiles (one a run, at the zoom of its first download) out of what was asked; how many"""
    return sum(hits.pop(probe(z), 0) for z in range(6, 18))


def tiles_asked():
    with LINZ.lock:
        return dict(LINZ.hits)


def args_for(tmp, name, bbox, *more, zooms=(10, 13)):
    return ("--out", os.path.join(tmp, name), "--cache", os.path.join(tmp, name + "-kept"), "--min-zoom", zooms[0],
            "--max-zoom", zooms[1], "--bbox", bbox, "--rate", 400) + more


def reference(tmp, bbox, *more, zooms=(10, 13)):
    """What the pack should hold: the builder's own made-up tiles, no LINZ"""
    name = "ref%d" % len(os.listdir(tmp))
    code, _ = run("--synthetic", "--out", os.path.join(tmp, name), "--min-zoom", zooms[0], "--max-zoom", zooms[1],
                  "--bbox", bbox, *more)
    assert code == 0
    return os.path.join(tmp, name, "maps")


def cache_is_whole(tmp, name):
    """Every kept tile is a whole picture (or the empty "nothing there"), and nothing half-written lies about"""
    ok = True
    kept = os.path.join(tmp, name + "-kept")
    for d, _, names in os.walk(kept):
        if d == kept:  # beside the tiles: the month's count of requests
            continue
        for n in names:
            with open(os.path.join(d, n), "rb") as f:
                data = f.read()
            if n.endswith(".tmp") or (data and bm.decode(data) is None):
                ok = False
    return ok


def test_plain(tmp):
    """Both maps through the pretend LINZ: right tiles, each asked for once; then nothing to do on a second run"""
    for aerial in ((), ("--aerial",)):
        LINZ.reset()
        a = args_for(tmp, "plain" + "".join(aerial), COAST, *aerial)
        code, out = run(*a)
        check(code == 0 and "Done" in out, "a plain run finishes: %s" % out[-300:])
        ref = reference(tmp, COAST, *aerial)
        check(same_map(os.path.join(a[1], "maps"), ref), "its tiles are the ones LINZ sent %s" % (aerial,))
        check(all_signed(a[1]), "every block is marked finished")
        hits = tiles_asked()
        check(pop_probes(hits) == 1, "one test tile was asked for first")
        twice = sorted(k for k, n in hits.items() if n == 2)
        empty = sorted(k for k in hits if aerial and side.synthetic_photo(*k) is None)
        check(hits and max(hits.values()) <= 2 and twice == empty and bool(empty) == bool(aerial),
              "every tile was asked for once, and \"nothing there\" twice before it's believed: %d" % len(twice))
        made = sorted(os.listdir(os.path.join(a[1], "maps", "aerial" if aerial else "topo")))
        check(made == ["10", "11", "12", "13", "info.txt"], "the zooms are under their names, with info.txt: %s" % made)
        check(cache_is_whole(tmp, "plain" + "".join(aerial)), "the kept tiles are whole")
        before = stamps(a[1])
        for extra in ((), ("--verify",)):
            LINZ.reset()
            code, out = run(*a, *extra)
            check(code == 0 and LINZ.total == 0, "a second run %s asks LINZ for nothing (%d)" % (extra, LINZ.total))
            check(stamps(a[1]) == before, "and writes no block again %s" % (extra,))
            check("already on the card" in out and "finished before" in out, "and says so")


def test_fast_and_paced(tmp):
    """Several tiles on their way at once; never more asked for a second than --rate"""
    LINZ.reset(lag=0.15)
    a = args_for(tmp, "lag", LAND)
    t = time.monotonic()
    code, _ = run(*a)
    took = time.monotonic() - t
    n = LINZ.total
    check(code == 0 and took < n * 0.15 / 2, "%d slow tiles took %.1f s, not the %.1f s of one at a time"
          % (n, took, n * 0.15))
    LINZ.reset()
    a = args_for(tmp, "paced", LAND)
    a = a[: a.index("--rate")] + ("--rate", 25)
    t = time.monotonic()
    code, _ = run(*a)
    took = time.monotonic() - t
    with LINZ.lock:
        times = sorted(LINZ.times)
    most = max(sum(1 for u in times if v <= u < v + 1.0) for v in times)
    check(code == 0 and most <= 32, "at most %d tiles were asked for in any one second (--rate 25)" % most)
    check(took >= (len(times) - 1) / 25.0 * 0.9, "so %d tiles took %.1f s" % (len(times), took))


def test_slow_server(tmp):
    """One of the four topo servers stops answering: the others carry the run, and nothing is missing"""
    LINZ.reset(slow_hosts={"b"})
    a = args_for(tmp, "slow", LAND, zooms=(10, 14))
    bm.HOST_REST = 30
    try:
        code, out = run(*a)
    finally:
        fast()
    check(code == 0 and "wouldn't come" not in out, "the run finishes with every tile: %s" % out[-300:])
    check("tiles-b" in out and "Leaving it alone" in out, "it says which server it's leaving alone")
    check(same_map(os.path.join(a[1], "maps"), reference(tmp, LAND, zooms=(10, 14))), "the map is complete and right")
    with LINZ.lock:
        b, total = LINZ.hosts.get("b", 0), LINZ.total
    check(b <= 12 and total > 80, "the silent server was asked %d times of %d" % (b, total))


def test_bad_tiles(tmp):
    """Tiles that fail a few times, arrive cut short or as junk, or get a wrong "nothing there" once: all fetched
    in the end, none kept damaged"""
    LINZ.reset()
    run(*args_for(tmp, "scout", LAND))
    t = sorted(k for k in tiles_asked() if k[0] == 13)[:5]
    rules = dict(fail_times={t[0]: 3}, cut_once={t[1]}, junk_once={t[2]}, empty_200={t[3]}, glitch_404={t[4]})
    LINZ.reset(**rules)
    a = args_for(tmp, "bad", LAND)
    code, out = run(*a)
    hits = tiles_asked()
    check(code == 0, "the run finishes: %s" % out[-300:])
    check(hits[t[0]] == 4 and all(hits[k] == 2 for k in t[1:]), "the bad tiles were asked for again: %s"
          % [hits[k] for k in t])
    check(same_map(os.path.join(a[1], "maps"), reference(tmp, LAND)), "and the map is complete and right")
    check(cache_is_whole(tmp, "bad"), "no damaged tile was kept")
    check("second or later try" in out, "the last line counts the extra tries")


def test_busy(tmp):
    """"Too many requests": wait as told, lose nothing; if LINZ says nothing else, stop and say why"""
    LINZ.reset(busy_first=2)
    a = args_for(tmp, "busy", LAND)
    code, out = run(*a)
    check(code == 0 and "asked to slow down" in out, "it waits and carries on: %s" % out[-300:])
    check(same_map(os.path.join(a[1], "maps"), reference(tmp, LAND)), "and the map is complete")
    b = args_for(tmp, "busier", LAND, "--aerial")
    for rules in (dict(busy=True), dict(busy_after=20)):  # from the first tile, and partway through
        LINZ.reset(**rules)
        code, out = run(*b)
        check(code == 1 and "too many requests" in out and "next month" in out and "Traceback" not in out,
              "nothing but 429s %s: it stops and says what that means: %s" % (rules, out[-300:]))
    LINZ.reset()
    code, out = run(*b)
    check(code == 0 and same_map(os.path.join(b[1], "maps"), reference(tmp, LAND, "--aerial")),
          "and the next run finishes the map")


def test_lost_tile(tmp):
    """A tile LINZ won't send: said at the end, its block left unfinished, its children still fetched; the next run
    asks only for it"""
    LINZ.reset()
    run(*args_for(tmp, "scout2", TWO))
    lost = sorted(k for k in tiles_asked() if k[0] == 12)[0]
    LINZ.reset(broken={lost})
    a = args_for(tmp, "lost", TWO)
    code, out = run(*a)
    check(code == 3 and "1 tile wouldn't come" in out and "Run the same command again" in out,
          "the last lines say a tile is missing: %s" % out[-400:])
    check("didn't come" in out and "another go" in out, "it had more goes at the end of the block")
    hits = tiles_asked()
    kids = [(13, 2 * lost[1] + dx, 2 * lost[2] + dy) for dx in (0, 1) for dy in (0, 1)]
    check(any(k in hits for k in kids), "its children at the next zoom were fetched all the same")
    packs = blocks(a[1])
    unsigned = [k for k, v in packs.items() if v[16:24] == bm.NOSIG]
    check(len(unsigned) == 1 and "/12/" in unsigned[0], "only its block is left unfinished: %s" % unsigned)
    LINZ.reset()
    code, out = run(*a)
    hits = tiles_asked()
    pop_probes(hits)
    check(code == 0 and list(hits) == [lost], "the next run asks for that tile only: %s" % sorted(hits))
    check(all_signed(a[1]) and same_map(os.path.join(a[1], "maps"), reference(tmp, TWO)),
          "and then the map is complete")


def test_key(tmp):
    """A wrong key is said at once, before anything is asked for or kept; one that stops working mid-run stops
    the run"""
    for aerial, status in (((), 403), (("--aerial",), 400)):
        LINZ.reset(refuse_status=status)
        a = args_for(tmp, "key" + "".join(aerial), LAND, *aerial)
        code, out = run(*a, key="not-the-key")
        check(code == 1 and "refused the key" in out, "a wrong key: %s" % out[-200:])
        check(LINZ.total == 1 and not os.path.exists(os.path.join(a[3], "aerial-webp"))
              and not os.path.exists(os.path.join(a[3], str(bm.LAYER_TOPO250))), "nothing else was asked or kept")
        LINZ.reset(refuse_after=12, refuse_status=status)
        code, out = run(*a)
        check(code == 1 and "refused the key" in out and "kept" in out, "a key that stops working: %s" % out[-200:])
        LINZ.reset()
        code, out = run(*a)
        check(code == 0 and same_map(os.path.join(a[1], "maps"), reference(tmp, LAND, *aerial)),
              "with a good key the run picks up and finishes")


def test_outage(tmp):
    """The internet goes away mid-run and comes back: the run waits, carries on, and nothing is missing"""
    for aerial, how in (((), None), (("--aerial",), None), ((), 503)):
        LINZ.reset(down_at=15, down_for=1.2, down_how=how)
        a = args_for(tmp, "out%s%s" % ("".join(aerial), how), LAND, *aerial)
        code, out = run(*a)
        check(code == 0 and "wouldn't come" not in out, "the run finishes with every tile: %s" % out[-300:])
        check("No answer from LINZ" in out and "answering again" in out, "it says it's waiting, and when it's back")
        check(same_map(os.path.join(a[1], "maps"), reference(tmp, LAND, *aerial)), "the map is complete and right")
    LINZ.reset(dead=True)
    a = args_for(tmp, "dead", LAND)
    code, out = run(*a)
    check(code == 1 and "didn't send a test tile" in out and "internet" in out,
          "no LINZ at all from the start: it says so and stops: %s" % out[-200:])


def test_kept_damage(tmp):
    """A kept tile that's damaged (a crash, a full disk) is thrown away and fetched again, not trusted"""
    LINZ.reset()
    a = args_for(tmp, "dmg", LAND)
    run(*a)
    ref = blocks(a[1])
    kept = os.path.join(a[3], str(bm.LAYER_TOPO50), "13")
    xdir = os.path.join(kept, sorted(os.listdir(kept))[0])
    victim = os.path.join(xdir, sorted(os.listdir(xdir))[0])
    with open(victim, "rb") as f:
        whole = f.read()
    with open(victim, "wb") as f:
        f.write(whole[: len(whole) // 3])
    with open(victim + ".999-1.tmp", "wb") as f:  # and half a tile left by a killed run
        f.write(whole[:100])
    shutil.rmtree(os.path.join(a[1], "maps"))
    LINZ.reset()
    code, out = run(*a)
    hits = tiles_asked()
    pop_probes(hits)
    check(code == 0 and len(hits) == 1 and list(hits)[0][0] == 13, "only the damaged tile is asked for again: %s"
          % sorted(hits))
    with open(victim, "rb") as f:
        check(f.read() == whole, "and kept whole this time")
    check(blocks(a[1]) == ref, "the map comes out the same")


def test_keep(tmp):
    """Keeping a tile on a PC where something holds the new file for a moment (Windows virus scanners do)"""
    net = bm.Net(100)
    src = bm.Source(KEY, os.path.join(tmp, "keep"), net, False)
    real = os.replace
    calls = []

    def held(a, b):
        calls.append(a)
        if len(calls) <= 3:
            raise PermissionError(errno.EACCES, "Access is denied")
        return real(a, b)

    path = os.path.join(tmp, "keep", "1", "2", "3.png")
    bm.os.replace = held
    try:
        src.keep(path, b"tile")
    finally:
        bm.os.replace = real
    with open(path, "rb") as f:
        check(f.read() == b"tile" and len(calls) == 4, "a tile held for a moment is kept on a later try")

    def always(a, b):
        raise PermissionError(errno.EACCES, "Access is denied")

    real_sleep, bm.time.sleep = bm.time.sleep, lambda s: None
    bm.os.replace = always
    try:
        src.keep(os.path.join(tmp, "keep", "1", "2", "4.png"), b"tile")
        check(src.unkept == 1 and os.listdir(os.path.join(tmp, "keep", "1", "2")) == ["3.png"],
              "one that can't be kept is let go, with nothing half-written left")
        stopped = None
        try:
            for i in range(30):
                src.keep(os.path.join(tmp, "keep", "1", "2", "%d.png" % (10 + i)), b"tile")
        except bm.Halt as e:
            stopped = str(e)
        check(stopped and "can't be kept" in stopped, "if none can be kept, the run stops and says where")
    finally:
        bm.os.replace = real
        bm.time.sleep = real_sleep


def test_card(tmp):
    """A card that doesn't take a write: tried again. One that goes on refusing doesn't stop the download: the run
    says so, finishes, and the next run writes what's missing without asking LINZ for anything."""
    real = open
    state = {"left": 0, "only": "", "err": errno.EIO}  # how many writes fail, for which zoom's blocks, and how

    def flaky(path, mode="r", *more, **kw):
        if str(path).endswith(".part") and "w" in mode and state["left"] and state["only"] in str(path):
            state["left"] -= 1
            raise OSError(state["err"], os.strerror(state["err"]), str(path))
        return real(path, mode, *more, **kw)

    z13 = os.sep + "13"  # the zoom's folder, 13.part while it's being made
    ref = reference(tmp, TWO, zooms=(10, 14))
    bm.open = flaky
    try:
        # two writes fail, the third goes through
        LINZ.reset()
        a = args_for(tmp, "card", TWO, zooms=(10, 14))
        state.update(left=2)
        code, out = run(*a)
        check(code == 0 and "The card didn't take" in out and "trying again" in out,
              "two failed writes: tried again, and the run finishes: %s" % out[-300:])
        check(same_map(os.path.join(a[1], "maps"), ref) and all_signed(a[1]), "the map is right")

        # the card takes nothing from zoom 13 on, from a first run: everything is downloaded all the same
        LINZ.reset()
        b = args_for(tmp, "card2", TWO, zooms=(10, 14))
        state.update(left=10 ** 6, only=z13)
        code, out = run(*b)
        asked = LINZ.total
        check(code == 4 and "isn't taking writes" in out and "The download carries on" in out
              and "aren't on the card" in out and "Traceback" not in out,
              "a card that stops taking writes: the run says so and carries on: %s" % out[-700:])
        left = blocks(b[1])
        check(any("/12/" in k for k in left) and not any("/13/" in k for k in left),
              "what the card took before that is on it")
        check(not os.path.exists(os.path.join(b[1], "maps", "topo", "info.txt")), "the map isn't called finished")
        state.update(left=0)
        before = stamps(b[1])
        LINZ.reset()
        code, out = run(*b)
        check(code == 0 and LINZ.total == 0 and asked > 100, "the next run asks LINZ for nothing (%d, after %d)"
              % (LINZ.total, asked))
        check(all(stamps(b[1])[k] == v for k, v in before.items()) and "finished before" in out
              and same_map(os.path.join(b[1], "maps"), ref), "and writes only what was missing")

        # it stops taking writes, then takes them again
        LINZ.reset()
        c = args_for(tmp, "card3", TWO, zooms=(10, 14))
        state.update(left=10, only=z13)  # two blocks, five tries each
        bm.CARD_LOOK = 0.01
        code, out = run(*c)
        check(code == 4 and "taking writes again" in out and "2 files of the map aren't on the card" in out,
              "a card that comes back is written to again: %s" % out[-700:])
        code, out = run(*c)
        check(code == 0 and same_map(os.path.join(c[1], "maps"), ref), "and the next run fills in the two")

        # no room left: said as that, at once
        fast()
        LINZ.reset()
        d = args_for(tmp, "card4", TWO, zooms=(10, 14))
        state.update(left=10 ** 6, only="", err=errno.ENOSPC)
        code, out = run(*d)
        check(code == 4 and "no room left" in out and "trying again" not in out and LINZ.total > 100,
              "a full card is said at once, and the download goes on: %s" % out[-400:])
    finally:
        bm.open = real
        fast()
    run(*a)
    stale = os.path.join(a[1], "maps", "topo", "13", "1_1.tdp.part")
    with real(stale, "wb") as f:
        f.write(b"half")
    code, out = run(*a)
    check(code == 0 and not os.path.exists(stale), "a half-written block left by a stop is cleared away")


def test_damaged_card(tmp):
    """Damage on the card: a file cut short is made again by any run, a changed byte by --verify; the rest are left"""
    LINZ.reset()
    a = args_for(tmp, "verify", TWO)
    run(*a)
    good = blocks(a[1])
    names = sorted(k for k in good if "/13/" in k)
    check(len(names) == 2, "two blocks at zoom 13")
    one, two = (os.path.join(a[1], n) for n in names)
    with open(one, "r+b") as f:  # a byte in a tile changes
        f.seek(bm.HDR + bm.INDEX + 50)
        byte = f.read(1)
        f.seek(bm.HDR + bm.INDEX + 50)
        f.write(bytes([byte[0] ^ 0x5A]))
    before = stamps(a[1])
    LINZ.reset()
    code, out = run(*a)
    check(code == 0 and stamps(a[1]) == before, "an ordinary run doesn't read whole files back")
    code, out = run(*a, "--verify")
    after = stamps(a[1])
    check(code == 0 and "is damaged: making it again" in out, "--verify finds the changed byte: %s" % out[-300:])
    check([k for k in after if after[k] != before[k]] == [names[0]], "and makes that one file again")
    check(blocks(a[1]) == good and LINZ.total == 0, "from the tiles kept on the PC, the same as before")
    with open(two, "r+b") as f:  # a file cut short
        f.truncate(os.path.getsize(two) - 1000)
    before = stamps(a[1])
    code, out = run(*a)
    after = stamps(a[1])
    check(code == 0 and [k for k in after if after[k] != before[k]] == [names[1]] and blocks(a[1]) == good,
          "a file cut short is made again by an ordinary run")


def test_older_pack(tmp):
    """Blocks written by the builder before this one (no mark in the header) are made again, from the kept tiles"""
    LINZ.reset()
    a = args_for(tmp, "older", LAND)
    run(*a)
    good = blocks(a[1])
    for k in good:
        with open(os.path.join(a[1], k), "r+b") as f:
            f.seek(16)
            f.write(bytes(16))
    LINZ.reset()
    code, out = run(*a)
    check(code == 0 and LINZ.total == 0 and blocks(a[1]) == good, "made again without asking LINZ for anything")
    check("from the PC" in out, "and it says where the tiles came from")


def test_more_map(tmp):
    """A block finished for the North Island alone isn't taken as finished when the South Island is wanted too"""
    strait = "174.20,-41.40,174.90,-41.00"
    LINZ.reset()
    a = args_for(tmp, "isl", strait)
    code, _ = run(*a, "--islands", "north")
    north = blocks(a[1])
    LINZ.reset()
    code, out = run(*a)
    both = blocks(a[1])
    check(code == 0 and sum(len(v) for v in both.values()) > sum(len(v) for v in north.values()),
          "asking for both islands adds the South Island's tiles to blocks already there")
    check(LINZ.total > 1, "which were fetched")
    before = stamps(a[1])
    LINZ.reset()
    code, out = run(*a)
    check(code == 0 and LINZ.total == 0 and stamps(a[1]) == before, "and then there's nothing more to do")


def test_max_fetch(tmp):
    """--max-fetch stops the run; for the aerial photos it's the month's count, over every run; a later run carries
    on without asking again for what it has"""
    LINZ.reset()
    a = args_for(tmp, "max", LAND, "--aerial")
    code, out = run(*a, "--max-fetch", 15)
    first = LINZ.total
    check(code == 2 and "--max-fetch" in out and "next month" in out, "it stops at the limit: %s" % out[-200:])
    check(first <= 15 + 8, "having asked about that many times (%d)" % first)
    code, out = run(*a, "--max-fetch", 15)
    check(code == 2 and LINZ.total == first and "this month" in out,
          "a second run in the same month asks for nothing more (%d)" % (LINZ.total - first))
    code, out = run(*a)
    hits = tiles_asked()
    pop_probes(hits)
    check(code == 0 and max(hits.values()) <= 2, "with room in the month, the next run asks for no tile again")
    check(same_map(os.path.join(a[1], "maps"), reference(tmp, LAND, "--aerial")), "and finishes the map")
    with open(os.path.join(a[3], "basemaps-asked.txt")) as f:
        month, n = f.read().split()
    check(month == bm.Month.now() and int(n) == LINZ.total,
          "the month's count is kept: %s of %d" % (n, LINZ.total))
    b = args_for(tmp, "max2", LAND)
    LINZ.reset()
    code, out = run(*b, "--max-fetch", 10)
    code2, out2 = run(*b)
    check(code == 2 and "--max-fetch" in out and code2 == 0, "for the topo maps the limit is for the one run")


def test_month(tmp):
    """The month's count starts from the tiles already kept this month, and from nothing in a new month"""
    kept = os.path.join(tmp, "m")
    tiles = os.path.join(kept, "aerial-webp", "10", "1")
    os.makedirs(tiles)
    long_ago = time.time() - 40 * 86400
    for i in range(7):
        path = os.path.join(tiles, "%d.webp" % i)
        with open(path, "wb") as f:
            f.write(b"x")
        if i < 3:
            os.utime(path, (long_ago, long_ago))
    m = bm.Month(kept, "webp")
    out = io.StringIO()
    with contextlib.redirect_stdout(out):
        n = m.total(5)
        bm._lines.join()
    check(n == 4 + 5 and "4 aerial tiles" in out.getvalue(),
          "with no count yet, the tiles kept this month are counted (older ones aren't), and it says so")
    m.save(5)
    check(bm.Month(kept, "webp").total(0) == 9, "and the count is there for the next run")
    with open(m.path, "w") as f:
        f.write("1999-01 123456\n")
    check(bm.Month(kept, "webp").total(2) == 2, "a count from another month starts again")
    # The month turns when it has by both clocks, this computer's and UTC's: an hour into the 1st in New Zealand
    # it's still the old month in UTC, and the old month's count goes on
    if not hasattr(time, "tzset"):  # Windows
        return
    real = time.time, time.gmtime, time.localtime, time.strftime
    zone = os.environ.get("TZ")
    clock = [calendar.timegm((2027, 1, 1, 0, 0, 0)) - 12 * 3600]  # 1 January, 01:00 in Auckland (UTC+13)
    try:
        os.environ["TZ"] = "Pacific/Auckland"
        time.tzset()
        time.time = lambda: clock[0]
        time.gmtime = lambda *a: real[1](*(a or (clock[0],)))
        time.localtime = lambda *a: real[2](*(a or (clock[0],)))
        time.strftime = lambda f, *a: real[3](f, *(a or (real[2](clock[0]),)))
        check(time.strftime("%Y-%m") == "2027-01" and bm.Month.now() == "2026-12",
              "early on the 1st in New Zealand the count is still December's: %s" % bm.Month.now())
        clock[0] += 13 * 3600
        check(bm.Month.now() == "2027-01", "and January's once it's January in UTC too")
    finally:
        time.time, time.gmtime, time.localtime, time.strftime = real
        if zone is None:
            os.environ.pop("TZ", None)
        else:
            os.environ["TZ"] = zone
        time.tzset()


def test_sea(tmp):
    """The aerial photos keep to where the finished topo map has something. LINZ's imagery covers the sea around the
    islands too, most of the tiles inside their outlines; on the topo map open sea is one flat colour, which the
    topo pack leaves out."""
    line = 175.58  # east of this the topo map is open sea; the photos are there all the same
    out, kept = os.path.join(tmp, "sea"), os.path.join(tmp, "sea-kept")
    common = ("--out", out, "--cache", kept, "--min-zoom", 10, "--max-zoom", 14, "--bbox", LAND, "--rate", 400)
    LINZ.reset(sea_east_of=line)
    code, text = run(*common)
    check(code == 0, "the topo map: %s" % text[-200:])
    topo = bm.pack_tiles(os.path.join(out, "maps", "topo"), 13)
    land13 = topo[13]
    check(land13 and all(x / 8192.0 * 360 - 180 < line for x, y in land13), "has no tiles in the open sea")
    LINZ.reset(sea_east_of=line)
    code, text = run(*common, "--aerial")
    got = tiles_asked()
    pop_probes(got)
    check(code == 0 and "open sea is left out" in text, "the photo run says what it keeps to: %s" % text[:400])
    check(all({(x, y) for z, x, y in got if z == zz} == topo[zz] for zz in (10, 11, 12, 13)),
          "up to zoom 13 the photos asked for are the topo map's tiles")
    at14 = [(x, y) for z, x, y in got if z == 14]
    check(at14 and all((x >> 1, y >> 1) in land13 for x, y in at14), "and after that, only what's under them")
    photos = bm.pack_tiles(os.path.join(out, "maps", "aerial"), 14)
    check(photos[13] == land13 and len(photos[14]) == len(at14), "and those are the photos on the card")
    LINZ.reset(sea_east_of=line)
    code, text = run(*common, "--aerial", "--with-sea")
    more = tiles_asked()
    pop_probes(more)
    check(code == 0 and more and not any(k in got for k in more)
          and all(x / 2.0 ** z * 360 - 180 >= line or z > 13 for z, x, y in more),
          "--with-sea fetches the rest, the sea (%d more)" % len(more))
    LINZ.reset()
    code, text = run("--out", os.path.join(tmp, "nomap"), "--cache", kept, "--aerial", "--rate", 400)
    check(code == 1 and "no finished topo map" in text and "Build the topo maps there first" in text
          and LINZ.total == 0, "a whole-island run with no topo map to keep to doesn't start: %s" % text[-300:])


def test_islands_and_rocks(tmp):
    """An island or a rock in the ocean that the zoomed-out map (Topo250) leaves out is on Topo50 all the same. The
    topo run looks at every Topo50 tile of the outline where Topo50 takes over, not only under Topo250's tiles with
    map; and the photos are wherever the topo map's closest zoom has something, zoomed out too."""
    line = 177.18  # east of this Topo250 shows plain sea; Topo50 has an island there
    out, kept = os.path.join(tmp, "rock"), os.path.join(tmp, "rock-kept")
    topo_root, photo_root = os.path.join(out, "maps", "topo"), os.path.join(out, "maps", "aerial")
    common = ("--out", out, "--cache", kept, "--min-zoom", 11, "--max-zoom", 14, "--bbox", TWO, "--rate", 400)
    whole = bm.pack_tiles(os.path.join(reference(tmp, TWO, zooms=(11, 14)), "topo"), 14)

    def east(z, tiles):
        return {(x, y) for x, y in tiles if x / 2.0 ** z * 360 - 180 >= line}

    LINZ.reset(sea250_east_of=line)
    code, text = run(*common)
    topo = bm.pack_tiles(topo_root, 14)
    check(code == 0 and all(topo[z] and not east(z, topo[z]) and east(z, whole[z]) for z in (11, 12)),
          "zoomed out (Topo250) the map has plain sea there: %s" % text[-200:])
    check(east(13, topo[13]) and topo[13] == whole[13] and topo[14] == whole[14],
          "zoomed in (Topo50) the island is found, all of it: %d of %d tiles at zoom 13"
          % (len(topo[13]), len(whole[13])))
    asked = LINZ.total
    code, text = run(*common)
    check(code == 0 and LINZ.total == asked, "and a second run asks for nothing")
    with open(os.path.join(topo_root, "info.txt")) as f:
        info = f.read()
    check(bm.WIDE in info and bm.topo_info(topo_root) == ("part", 14, True),
          "the pack says Topo50 was looked for everywhere: %s" % (bm.topo_info(topo_root),))

    LINZ.reset(sea250_east_of=line)
    code, text = run(*common, "--aerial")
    photos = bm.pack_tiles(photo_root, 14)
    check(code == 0 and photos[13] == topo[13] and photos[14] == topo[14] and "whole outline" not in text,
          "the photos are there too, zoomed in: %s" % text[-200:])
    check(all(photos[z] == whole[z] and east(z, photos[z]) for z in (11, 12)),
          "and zoomed out, where the topo map itself shows plain sea")

    # A topo map that hasn't had Topo50 looked for everywhere (an earlier builder's) may lack an island or a rock:
    # the photos are made from it all the same, and it's said
    with open(os.path.join(topo_root, "info.txt"), "w") as f:
        f.write(info.replace(bm.WIDE + "\n", ""))
    asked = LINZ.total
    code, text = run(*common, "--aerial")
    check(code == 0 and "hasn't had Topo50 looked for over the whole outline" in text
          and "Running the topo command again" in text and LINZ.total == asked,
          "a topo map from before that is said: %s" % text[:500])
    with open(os.path.join(topo_root, "info.txt"), "w") as f:
        f.write(info)

    # LINZ has only ever been asked for tiles near the map. If it won't answer for one far out, the run looks
    # where the earlier builders did (and finishes), says so, and the pack doesn't claim the whole outline
    far, far_kept = os.path.join(tmp, "rock3"), os.path.join(tmp, "rock3-kept")
    there = ("--out", far, "--cache", far_kept, "--min-zoom", 11, "--max-zoom", 14, "--bbox", TWO, "--rate", 400)
    far_topo = os.path.join(far, "maps", "topo")
    LINZ.reset(sea250_east_of=line, broken={(13, x, y) for x, y in east(13, whole[13])})
    code, text = run(*there)
    got = bm.pack_tiles(far_topo, 14)
    asked_east = [t for t in tiles_asked() if t[0] == 13 and (t[1], t[2]) in east(13, whole[13])]
    check(code == 0 and "LINZ doesn't answer for a Topo50 tile well away from the map" in text
          and not east(13, got[13]) and len(asked_east) == 1,
          "with no answer far out, it looks only under Topo250's tiles: %s" % text[-300:])
    check(bm.topo_info(far_topo) == ("part", 14, False), "and the pack doesn't say the whole outline was looked at")
    LINZ.reset(sea250_east_of=line, forbidden={(13, x, y) for x, y in east(13, whole[13])})
    code, text = run("--out", far + "b", "--cache", far_kept + "b", "--min-zoom", 11, "--max-zoom", 14,
                     "--bbox", TWO, "--rate", 400)
    check(code == 0 and "LINZ doesn't answer for a Topo50 tile well away from the map" in text
          and "refused the key" not in text,
          "\"not with this key\" for a tile far out isn't taken for a bad key: %s" % text[-300:])
    LINZ.reset(sea250_east_of=line)
    code, text = run(*there)
    got = bm.pack_tiles(far_topo, 14)
    check(code == 0 and got[13] == whole[13] and got[14] == whole[14] and bm.topo_info(far_topo)[2],
          "the next run, with LINZ answering, finds the island")

    # A part where Topo250 has nothing at all: Topo50 is looked at all the same, and the pack starts at its zoom
    only, only_kept = os.path.join(tmp, "rock4"), os.path.join(tmp, "rock4-kept")
    box = "177.20,-38.56,177.28,-38.44"
    LINZ.reset(sea250_east_of=line)
    code, text = run("--out", only, "--cache", only_kept, "--min-zoom", 10, "--max-zoom", 14, "--bbox", box,
                     "--rate", 400)
    ref = reference(tmp, box, zooms=(13, 14))
    check(code == 0 and sorted(os.listdir(os.path.join(only, "maps", "topo"))) == ["13", "14", "info.txt"]
          and same_map(os.path.join(only, "maps"), ref),
          "where Topo250 has nothing at all, Topo50 is still found: %s" % text[-300:])
    LINZ.reset(sea250_east_of=line)
    code, text = run("--out", only, "--cache", only_kept, "--min-zoom", 10, "--max-zoom", 14, "--bbox", box,
                     "--rate", 400, "--aerial")
    photos = bm.pack_tiles(os.path.join(only, "maps", "aerial"), 14)
    check(code == 0 and sorted(photos) == [10, 11, 12, 13, 14]
          and photos[13] == bm.pack_tiles(os.path.join(only, "maps", "topo"), 13)[13],
          "and its photos are made, zoomed out too: %s" % sorted(photos))

    # Open sea on both maps stays out, as before
    sea, sea_kept = os.path.join(tmp, "rock2"), os.path.join(tmp, "rock2-kept")
    both = ("--out", sea, "--cache", sea_kept, "--min-zoom", 11, "--max-zoom", 14, "--bbox", TWO, "--rate", 400)
    LINZ.reset(sea_east_of=line)
    code, text = run(*both)
    LINZ.reset(sea_east_of=line)
    code2, text = run(*both, "--aerial")
    photos = bm.pack_tiles(os.path.join(sea, "maps", "aerial"), 14)
    check(code == 0 and code2 == 0 and all(photos[z] and not east(z, photos[z]) for z in (11, 12, 13))
          and not {(x, y) for x, y in photos[14] if (x >> 1, y >> 1) not in photos[13]},
          "what is open sea on Topo50 too has no photos")


def test_topo_for_photos(tmp):
    """Half a topo map mustn't quietly make half a photo map: the topo map the photos keep to has to be a finished
    one for the islands they're of. Its info.txt (written last) says what a finished run made."""
    out, kept = os.path.join(tmp, "cover"), os.path.join(tmp, "cover-kept")
    topo = os.path.join(out, "maps", "topo")
    small = ("--out", out, "--cache", kept, "--min-zoom", 6, "--max-zoom", 7, "--rate", 400)
    LINZ.reset()
    code, text = run(*small, "--islands", "north")
    with open(os.path.join(topo, "info.txt")) as f:
        first = f.readline()
    check(code == 0 and first.startswith("North Island "), "a North Island topo map: %s" % text[-200:])
    check(bm.topo_info(topo) == ("north", 7, True), "says what it is: %s" % (bm.topo_info(topo),))
    for islands in ("both", "south"):
        LINZ.reset()
        code, text = run(*small, "--aerial", "--islands", islands)
        check(code == 1 and "is the North Island only" in text and "--islands north keeps to it" in text
              and LINZ.total == 0 and not os.path.exists(os.path.join(out, "maps", "aerial")),
              "photos of %s don't start with only the North Island's topo map: %s" % (islands, text[-300:]))
    LINZ.reset()
    code, text = run(*small, "--aerial", "--islands", "north")
    photos = bm.pack_tiles(os.path.join(out, "maps", "aerial"), 7)
    check(code == 0 and "open sea is left out" in text and photos[7] == bm.pack_tiles(topo, 7)[7],
          "the North Island's photos keep to it: %s" % text[-200:])
    check("finished (tiles that" not in text and "whole outline" not in text, "with nothing to warn of")

    # A run of an earlier builder that was stopped left its half-made zoom under the zoom's own name: the finished
    # map is what info.txt says, and the photos past it go by its closest zoom
    half = {(253, 156): b"0123456789"}
    bm.write_block(os.path.join(topo, "8"), 8, 3, 2, half, bm.FMT_PALETTE)
    LINZ.reset()
    code, text = run(*small[:4], "--min-zoom", 6, "--max-zoom", 8, "--rate", 400, "--aerial", "--islands", "north")
    photos = bm.pack_tiles(os.path.join(out, "maps", "aerial"), 8)
    check(code == 0 and len(photos[8]) > 4 * len(half)
          and all((x >> 1, y >> 1) in photos[7] for x, y in photos[8]),
          "a half-made topo zoom doesn't cut the photos down (%d at zoom 8)" % len(photos.get(8, ())))
    check("finished (tiles that" not in text, "nor is it anything to warn of")
    shutil.rmtree(os.path.join(topo, "8"))

    # A block of the finished map that a tile wouldn't come for (no mark): the photos are made, and it's said
    name = sorted(k for k in blocks(topo) if k.startswith("7/"))[0]
    with open(os.path.join(topo, name), "r+b") as f:
        mark = f.read(24)[16:]
        f.seek(16)
        f.write(bm.NOSIG)
    LINZ.reset()
    code, text = run(*small, "--aerial", "--islands", "north")
    check(code == 0 and "1 block of that topo map isn't finished" in text
          and "Running the topo command again" in text and LINZ.total == 0,
          "an unfinished block of the topo map is said: %s" % text[:500])
    with open(os.path.join(topo, name), "r+b") as f:
        f.seek(16)
        f.write(mark)

    # A part (--bbox) may be anywhere the topo map is; where it has nothing, there's nothing to fetch
    LINZ.reset()
    code, text = run("--out", out, "--cache", kept, "--min-zoom", 10, "--max-zoom", 11, "--rate", 400, "--aerial",
                     "--bbox", LAND)
    check(code == 0 and "open sea is left out" in text, "a part inside the topo map is made: %s" % text[-200:])
    LINZ.reset()
    code, text = run("--out", out, "--cache", kept, "--min-zoom", 10, "--max-zoom", 11, "--rate", 400, "--aerial",
                     "--bbox", "170.00,-44.00,170.20,-43.90")
    check(code == 1 and "nothing where these photos would be" in text and LINZ.total == 0,
          "a part outside it has nothing to fetch, and says so: %s" % text[-300:])

    # A --bbox topo map is no whole island's
    part = os.path.join(tmp, "cover-part")
    LINZ.reset()
    code, text = run("--out", part, "--cache", kept, "--min-zoom", 10, "--max-zoom", 11, "--rate", 400,
                     "--bbox", LAND)
    check(code == 0 and bm.topo_info(os.path.join(part, "maps", "topo"))[:2] == ("part", 11), "a part's topo map")
    LINZ.reset()
    code, text = run("--out", part, "--cache", kept, "--min-zoom", 6, "--max-zoom", 7, "--rate", 400, "--aerial",
                     "--islands", "north")
    check(code == 1 and "only a part of the country" in text and LINZ.total == 0,
          "an island's photos don't start with a part's topo map: %s" % text[-300:])

    # What the first builders wrote in info.txt is read too
    old = os.path.join(tmp, "cover-old")
    os.makedirs(old)
    with open(os.path.join(old, "info.txt"), "w") as f:
        f.write("Topo250 and Topo50, North Island, 2026-12-01\nSourced from Toitu Te Whenua LINZ, CC BY 4.0\n"
                "zoom 8-15, Topo50 from 13\n")
    check(bm.topo_info(old) == ("north", 15, False), "the first builder's info.txt: %s" % (bm.topo_info(old),))
    with open(os.path.join(old, "info.txt"), "w") as f:
        f.write("Both islands 2026-12-20\nTopo250 and Topo50\nSourced from Toitu Te Whenua LINZ, CC BY 4.0\n"
                "zoom 8-15, Topo50 from 13\n")
    check(bm.topo_info(old) == ("both", 15, False) and bm.topo_info(os.path.join(tmp, "cover-none")) is None,
          "both islands', and none at all")


def test_whole_zooms(tmp):
    """A zoom's folder gets its name when the zoom is all there; until then it's <zoom>.part, which the T-Deck
    doesn't look in, and so are the zooms after it"""
    ref = reference(tmp, TWO, zooms=(10, 14))
    second = sorted(k for k in blocks(ref) if "/13/" in k)[1].split("/")[-1]
    real = open

    def flaky(path, mode="r", *more, **kw):
        if str(path).endswith(second + ".part") and "w" in mode and os.sep + "13" in str(path):
            raise OSError(errno.EIO, os.strerror(errno.EIO), str(path))
        return real(path, mode, *more, **kw)

    LINZ.reset()
    a = args_for(tmp, "zooms", TWO, zooms=(10, 14))
    root = os.path.join(a[1], "maps", "topo")
    bm.open = flaky
    try:
        code, out = run(*a)
    finally:
        bm.open = real
    check(code == 4 and sorted(os.listdir(root)) == ["10", "11", "12", "13.part", "14.part"],
          "a zoom with a block missing keeps its .part name, and so does the one after: %s" % sorted(os.listdir(root)))
    code, out = run(*a)
    check(code == 0 and sorted(os.listdir(root)) == ["10", "11", "12", "13", "14", "info.txt"]
          and same_map(os.path.join(a[1], "maps"), ref), "the next run finishes them and gives them their names")

    # A folder that can't be given its name (something has it open): the run says so, and the next one names it
    b = args_for(tmp, "zooms2", TWO, zooms=(10, 12))
    root = os.path.join(b[1], "maps", "topo")
    rename, waits = bm._rename, bm.NAME_WAITS

    def stuck(old, new):
        if old.endswith("11.part"):
            raise PermissionError(errno.EACCES, "Access is denied", old)
        return rename(old, new)

    bm._rename, bm.NAME_WAITS = stuck, (0.01, 0.01)
    LINZ.reset()
    try:
        code, out = run(*b)
    finally:
        bm._rename, bm.NAME_WAITS = rename, waits
    check(code == 4 and sorted(os.listdir(root)) == ["10", "11.part", "12.part"]
          and "couldn't be given its name" in out and "it only gives the folders their names" in out
          and "Finished, but not complete" in out,
          "a folder that can't be renamed is said, with what to do: %s" % out[-400:])
    asked = LINZ.total
    code, out = run(*b)
    check(code == 0 and sorted(os.listdir(root)) == ["10", "11", "12", "info.txt"] and LINZ.total == asked,
          "and the next run only gives the folders their names")


def test_stopped_zoom(tmp):
    """A photo run that reaches the month's allowance partway through a zoom leaves that zoom as <zoom>.part: the
    T-Deck goes on finding whole zooms only, and the next month's run finishes it and gives it its name"""
    LINZ.reset()
    full = args_for(tmp, "stopz-all", TWO, "--aerial", "--workers", 1)
    code, out = run(*full)
    hits = tiles_asked()
    probes = pop_probes(hits)
    ref = os.path.join(full[1], "maps", "aerial")
    at13 = bm.pack_tiles(ref, 13)[13]
    first = min((x // 64, y // 64) for x, y in at13)
    upto = probes + sum(n for (z, x, y), n in hits.items() if z < 13 or (x // 64, y // 64) == first)
    check(code == 0 and len({(x // 64, y // 64) for x, y in at13}) == 2, "the whole photo map, two blocks at 13")

    a = args_for(tmp, "stopz", TWO, "--aerial", "--workers", 1)
    root = os.path.join(a[1], "maps", "aerial")
    LINZ.reset()
    code, out = run(*a, "--max-fetch", upto + 2)
    names = sorted(os.listdir(root))
    check(code == 2 and names == ["10", "11", "12", "13.part"],
          "stopped in zoom 13's second block: its folder hasn't its name yet (%s)" % names)
    check(all(same_map(os.path.join(root, z), os.path.join(ref, z)) for z in ("10", "11", "12"))
          and len(blocks(os.path.join(root, "13.part"))) == 1 and not os.path.exists(os.path.join(root, "info.txt")),
          "the zooms with their names are whole, and the block that was done is kept")
    code, out = run(*a, "--max-fetch", upto + 2)
    check(code == 2 and sorted(os.listdir(root)) == names, "the same month again: nothing changes")
    with open(os.path.join(a[3], "basemaps-asked.txt"), "w") as f:
        f.write("1999-01 1\n")
    code, out = run(*a, "--max-fetch", upto + 2)
    check(code == 0 and sorted(os.listdir(root)) == ["10", "11", "12", "13", "info.txt"] and same_map(root, ref),
          "the next month: zoom 13 is finished and gets its name: %s" % sorted(os.listdir(root)))
    again = tiles_asked()
    pop_probes(again)
    check(again == hits, "and over the three runs every tile was asked for as often as one unbroken run asks")


def test_frozen_window(tmp):
    """A window that stops taking output (Windows: a click in it selects text, and holds the program's output until
    a key is pressed) doesn't hold up the download"""
    LINZ.reset()
    a = args_for(tmp, "frozen", TWO)
    run(*a)
    whole = LINZ.total  # what a whole run asks for
    shutil.rmtree(os.path.join(tmp, "frozen"))
    shutil.rmtree(os.path.join(tmp, "frozen-kept"))
    LINZ.reset()

    class Window(io.StringIO):
        thaw = threading.Event()

        def write(self, text):
            self.thaw.wait()
            return super().write(text)

    window = Window()
    result = {}

    def go():
        with contextlib.redirect_stdout(window):
            result["code"] = bm.main([str(v) for v in a])

    th = threading.Thread(target=go)
    th.start()
    until = time.monotonic() + 20
    while not os.path.exists(os.path.join(a[1], "maps", "topo", "info.txt")) and time.monotonic() < until:
        time.sleep(0.05)
    check(LINZ.total == whole and th.is_alive() and window.getvalue() == "",
          "the whole map was fetched and written while the window took nothing (%d of %d)" % (LINZ.total, whole))
    window.thaw.set()
    th.join(20)
    said.append(window.getvalue())
    check(result.get("code") == 0 and "Done" in window.getvalue() and all_signed(a[1]),
          "and when it lets go, everything that was said is there")


WRAP = """import sys
sys.path.insert(0, %r)
import build_mappack as bm
bm.URL = %r
bm.BASEMAPS_URL = %r
sys.exit(bm.main())
"""


def test_stop(tmp):
    """Ctrl+C: a plain message, nothing half-written, and the next run carries on"""
    fast()
    wrap = os.path.join(tmp, "wrap.py")
    with open(wrap, "w") as f:
        f.write(WRAP % (HERE, bm.URL, bm.BASEMAPS_URL))
    big = "175.30,-39.40,175.80,-39.00"
    a = args_for(tmp, "stop", big, zooms=(10, 13))
    a = a[: a.index("--rate")] + ("--rate", 40)
    LINZ.reset()
    env = dict(os.environ, LINZ_LDS_KEY=KEY, PYTHONUNBUFFERED="1")
    windows = os.name == "nt"
    p = subprocess.Popen([sys.executable, wrap] + [str(v) for v in a], env=env, stdout=subprocess.PIPE,
                         stderr=subprocess.STDOUT, text=True,
                         creationflags=subprocess.CREATE_NEW_PROCESS_GROUP if windows else 0)
    until = time.monotonic() + 20
    while LINZ.total < 60 and time.monotonic() < until:
        time.sleep(0.05)
    try:
        p.send_signal(signal.CTRL_BREAK_EVENT if windows else signal.SIGINT)
        out, _ = p.communicate(timeout=30)
    except (OSError, subprocess.TimeoutExpired) as e:
        p.kill()
        out, _ = p.communicate()
        if windows:
            print("note: the stop couldn't be sent here (%s): not checked" % type(e).__name__)
            return
    said.append(out)
    check(p.returncode == 130 and "Stopped." in out and "Traceback" not in out,
          "a stopped run says so plainly (exit %s): %s" % (p.returncode, out[-400:]))
    asked = LINZ.total
    check(60 <= asked < 400, "it stopped partway (%d asked)" % asked)
    check(cache_is_whole(tmp, "stop"), "every kept tile is whole and nothing half-written is left")
    code, out = run(*a)
    hits = tiles_asked()
    check(code == 0 and LINZ.total > asked, "the next run fetches the rest")
    check(pop_probes(hits) == 2 and max(hits.values()) <= 2 and sum(1 for n in hits.values() if n > 1) <= 8,
          "and asks only for what's missing")
    check(same_map(os.path.join(a[1], "maps"), reference(tmp, big)), "and finishes the map")


def test_parts():
    """The block file's own checks"""
    with tempfile.TemporaryDirectory() as d:
        items = {(64 * 5 + 1, 64 * 7 + 2): b"one", (64 * 5 + 3, 64 * 7): b"three!", (64 * 5, 64 * 7 + 63): b"x" * 70000}
        sig = bm.block_sig("r", 1, 9, sorted(items))
        size = bm.write_block(d, 9, 5, 7, items, 1, sig)
        path = os.path.join(d, "5_7.tdp")
        check(os.path.getsize(path) == size == 32 + 64 * 64 * 8 + 3 + 6 + 70000, "the file's size")
        check(bm.read_block(path, 9, 1, 5, 7, sig, True) == set(items), "read back, with its checksum")
        for wrong in ((8, 1, 5, 7, sig), (9, 0, 5, 7, sig), (9, 1, 6, 7, sig), (9, 1, 5, 7, bytes(8)),
                      (9, 1, 5, 7, bm.block_sig("r", 1, 9, sorted(items)[:2]))):
            check(bm.read_block(path, *wrong) is None, "not taken for another block's, or another recipe's")
        with open(path, "rb") as f:
            raw = f.read()
        # what the T-Deck reads (main/tiles.c): the magic, the format at byte 7, an entry at 32 + 8 * (iy * 64 + ix)
        off, n = struct.unpack_from("<II", raw, 32 + 8 * (2 * 64 + 1))
        check(raw[:4] == b"TDPK" and raw[7] == 1 and raw[off:off + n] == b"one", "the T-Deck's way in still works")
        bm.write_block(d, 9, 5, 7, items, 1)
        check(bm.read_block(path, 9, 1, 5, 7, sig) is None and bm.read_block(path, 9, 1, 5, 7, bm.NOSIG) is None,
              "an unfinished block is never taken for a finished one")
    check(bm.brief(TimeoutError()) == "timed out" and "key" not in bm.brief(ConnectionError("...key=abc...")),
          "a network error is put in plain words, without the address")


def main():
    if not features.check("webp"):
        print("this Pillow has no WebP: the aerial checks need it")
        return 1
    fast()
    tests = [test_plain, test_fast_and_paced, test_slow_server, test_bad_tiles, test_busy, test_lost_tile, test_key,
             test_outage, test_kept_damage, test_keep, test_card, test_damaged_card, test_older_pack, test_more_map,
             test_max_fetch, test_month, test_sea, test_islands_and_rocks, test_topo_for_photos, test_whole_zooms,
             test_stopped_zoom, test_frozen_window, test_stop]
    only = sys.argv[1:]
    test_parts()
    for t in tests:
        if only and t.__name__ not in only:
            continue
        tmp = tempfile.mkdtemp(prefix="kdmap_")
        started = time.monotonic()
        try:
            t(tmp)
        except Exception as e:
            check(False, "%s broke: %s: %s" % (t.__name__, type(e).__name__, e))
            import traceback
            traceback.print_exc()
        finally:
            shutil.rmtree(tmp, ignore_errors=True)
        print("%-22s %5.1f s" % (t.__name__, time.monotonic() - started))
    check(not any(KEY in text for text in said), "the key is never shown")
    check(not any("Traceback" in text for text in said), "no run ended in a traceback")
    print("map builder: %d checks, %d failed" % (checks, fails))
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
