#!/usr/bin/env python3
"""Scrape the official F1 driver photos and publish small copies for JM-01.

formula1.com/en/drivers has one full-body cutout per driver (transparent PNG-like
WebP). This fetches that page with Scrapling, matches each card to a Jolpica
driver code (VER, HAM, ...), crops a head-and-shoulders square and writes:

  drivers/v1/<CODE>.png   96x96 PNG for the settings page at jm01.local
  drivers/v1/<CODE>.bin   80x80 raw image the display draws (see write_bin)
  drivers/v1/index.json   which codes have a photo

Fail-closed like generate.py: if the page looks wrong (too few drivers matched,
an image fails to load) nothing is written and the previous photos stay.

  python driver_photos.py --dry-run                         # live, no write
  python driver_photos.py --fixture page.html --drivers standings.json --dry-run
  python driver_photos.py --publish                         # live, commit+push

Needs `pip install -r requirements.txt` (Scrapling + Pillow). The schedule
generator (generate.py) still needs nothing beyond the standard library.
"""
from __future__ import annotations

import argparse
import io
import json
import os
import re
import shutil
import struct
import sys
import tempfile
import unicodedata
import urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(HERE)
sys.path.insert(0, HERE)

DRIVERS_PAGE = "https://www.formula1.com/en/drivers"
JOLPICA_DRIVERS = "https://api.jolpi.ca/ergast/f1/current/drivers.json?limit=100"   # default page is 30
IMG_HOST = "https://media.formula1.com/"
OUT_DIR = os.path.join(REPO, "drivers", "v1")   # bump v1 if the .bin format changes
UA = "jm01-scraper/1.0 (+https://github.com/byalex33/jm01)"

WEB_SIZE = 96          # settings page avatar (shown at ~36 px, sharp on phones)
DEV_SIZE = 80          # device photo, drawn 1:1 on the 240x240 screen
MIN_MATCHED = 15       # fewer than this means the page changed: keep the old photos
MAX_IMG_BYTES = 3_000_000

BIN_MAGIC = b"JMIM"
BIN_CF_RGB565A8 = 1    # LVGL 9 LV_COLOR_FORMAT_RGB565A8 layout


class PhotoError(Exception):
    pass


# ---------------------------------------------------------------- matching

def norm(s: str) -> str:
    """'Hülkenberg' -> 'hulkenberg', 'Pérez' -> 'perez'."""
    s = unicodedata.normalize("NFKD", s)
    s = "".join(c for c in s if not unicodedata.combining(c))
    return re.sub(r"[^a-z ]", "", s.lower()).strip()


def jolpica_drivers(doc: dict) -> list[dict]:
    """Drivers from either /current/drivers.json or /current/driverStandings.json."""
    mr = doc.get("MRData", {})
    if "DriverTable" in mr:
        drivers = mr["DriverTable"].get("Drivers", [])
        # Jolpica pages its results; a short list would silently drop drivers
        if len(drivers) < int(mr.get("total", 0)):
            raise PhotoError(f"Jolpica returned {len(drivers)} of {mr['total']} drivers (paged?)")
        return drivers
    lists = mr.get("StandingsTable", {}).get("StandingsLists", [])
    return [r["Driver"] for r in lists[0].get("DriverStandings", [])] if lists else []


def parse_cards(html: str) -> list[tuple[str, str]]:
    """(name, image url) for each driver card on the F1 drivers page."""
    from scrapling.parser import Selector

    page = Selector(html)
    cards, seen = [], set()
    for img in page.css('img[alt][src*="media.formula1.com"]'):
        name, src = img.attrib["alt"].strip(), img.attrib["src"]
        # Driver photos live under /common/f1/<year>/<team>/<id>/...right.webp;
        # sponsor logos and app badges on the same page do not.
        if not re.search(r"/common/f1/\d{4}/[a-z0-9]+/[a-z]{6}\d{2}/[^/]+\.(webp|png)$", src):
            continue
        if not src.startswith(IMG_HOST) or name in seen:
            continue
        seen.add(name)
        cards.append((name, src))
    return cards


def match(cards, drivers) -> tuple[dict[str, str], list[str]]:
    """({code: image url}, [names of cards that matched no driver]). A card
    matches a driver when its name ends with the driver's family name and
    contains one of their given names ("Kimi Antonelli" vs Jolpica's "Andrea
    Kimi Antonelli" matches on surname + "kimi")."""
    out: dict[str, str] = {}
    unmatched: list[str] = []
    for name, src in cards:
        n = norm(name)
        hits = []
        for d in drivers:
            fam, given = norm(d.get("familyName", "")), norm(d.get("givenName", "")).split()
            if fam and d.get("code") and n.endswith(fam) and any(g in n.split() for g in given):
                hits.append(d["code"])
        if len(hits) == 1 and hits[0] not in out:
            out[hits[0]] = src
        else:
            print(f"  card {name!r}: {'no driver' if not hits else 'ambiguous ' + str(hits)}")
            unmatched.append(name)
    return out, unmatched


# ---------------------------------------------------------------- images

def head_square(img):
    """Square head-and-shoulders crop of a full-body cutout (RGBA)."""
    alpha = img.getchannel("A")
    bbox = alpha.point(lambda a: 255 if a > 40 else 0).getbbox()
    if not bbox:
        raise PhotoError("image is fully transparent")
    x0, y0, x1, y1 = bbox
    body_h = y1 - y0
    side = int(body_h * 0.30)
    # Centre on the head: the opaque columns in the top slice of the figure.
    head = alpha.crop((0, y0, img.width, y0 + int(body_h * 0.10))).point(lambda a: 255 if a > 40 else 0)
    hb = head.getbbox() or (x0, 0, x1, 1)
    cx = (hb[0] + hb[2]) // 2
    top = max(0, y0 - int(side * 0.06))
    left = cx - side // 2
    # Pad with transparency where the square runs off the photo's edges.
    from PIL import Image
    sq = Image.new("RGBA", (side, side), (0, 0, 0, 0))
    sq.paste(img.crop((left, top, left + side, top + side)), (0, 0))
    return sq


def circle_mask(size: int, ss: int = 4):
    """Anti-aliased disc, drawn 4x up and scaled down."""
    from PIL import Image, ImageDraw
    big = Image.new("L", (size * ss, size * ss), 0)
    ImageDraw.Draw(big).ellipse((0, 0, size * ss - 1, size * ss - 1), fill=255)
    return big.resize((size, size), Image.LANCZOS)


def bin_bytes(sq) -> bytes:
    """Device image: 12-byte header then LVGL RGB565A8 pixels.

    header: b"JMIM", u16 width, u16 height, u8 format (1 = RGB565A8), 3 zero bytes
    pixels: width*height RGB565 little-endian (the canvas's own byte order),
            then width*height A8. Colour is premultiplied by nothing: LVGL blends
            it with the alpha plane.
    The photo is masked to a circle so it sits inside a drawn ring.
    """
    from PIL import Image, ImageChops
    im = sq.resize((DEV_SIZE, DEV_SIZE), Image.LANCZOS)
    a = ImageChops.multiply(im.getchannel("A"), circle_mask(DEV_SIZE))
    rgb = im.convert("RGB").tobytes()
    px = bytearray()
    for i in range(0, len(rgb), 3):
        r, g, b = rgb[i], rgb[i + 1], rgb[i + 2]
        px += struct.pack("<H", ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3))
    head = BIN_MAGIC + struct.pack("<HHB3x", DEV_SIZE, DEV_SIZE, BIN_CF_RGB565A8)
    return head + bytes(px) + a.tobytes()


def png_bytes(sq) -> bytes:
    from PIL import Image
    buf = io.BytesIO()
    sq.resize((WEB_SIZE, WEB_SIZE), Image.LANCZOS).save(buf, "PNG", optimize=True)
    return buf.getvalue()


def load_image(data: bytes):
    from PIL import Image
    if len(data) > MAX_IMG_BYTES:
        raise PhotoError(f"image too big ({len(data)} bytes)")
    img = Image.open(io.BytesIO(data))
    img.load()
    if img.width < 200 or img.height < 400:
        raise PhotoError(f"image too small ({img.width}x{img.height})")
    return img.convert("RGBA")


# ---------------------------------------------------------------- fetching

def fetch_page(url: str) -> str:
    from scrapling.fetchers import Fetcher
    page = Fetcher.get(url, timeout=30, stealthy_headers=True)
    if page.status != 200:
        raise PhotoError(f"{url} -> HTTP {page.status}")
    return page.html_content


def fetch_image(url: str) -> bytes:
    from scrapling.fetchers import Fetcher
    r = Fetcher.get(url, timeout=30, stealthy_headers=True)
    if r.status != 200:
        raise PhotoError(f"{url} -> HTTP {r.status}")
    return r.body


def fetch_json(url: str) -> dict:
    req = urllib.request.Request(url, headers={"User-Agent": UA})
    with urllib.request.urlopen(req, timeout=20) as r:  # noqa: S310 (fixed https host)
        return json.loads(r.read().decode("utf-8"))


# ---------------------------------------------------------------- main

def build(cards_html: str, drivers: list[dict], get_image, out_dir: str) -> dict[str, str]:
    cards = parse_cards(cards_html)
    print(f"{len(cards)} driver cards on the page, {len(drivers)} Jolpica drivers")
    found, unmatched = match(cards, drivers)
    # Every card on the page is a race driver, so every one must match: a partial
    # set would delete the missing drivers' photos when the folder is swapped.
    if unmatched:
        raise PhotoError(f"{len(unmatched)} driver card(s) matched no Jolpica driver: {', '.join(unmatched)}")
    if len(found) < MIN_MATCHED:
        raise PhotoError(f"only {len(found)} drivers matched (need {MIN_MATCHED}); page layout changed?")
    tmp = tempfile.mkdtemp(prefix="jm01photos-")
    try:
        for code, src in sorted(found.items()):
            sq = head_square(load_image(get_image(src)))
            with open(os.path.join(tmp, f"{code}.png"), "wb") as f:
                f.write(png_bytes(sq))
            with open(os.path.join(tmp, f"{code}.bin"), "wb") as f:
                f.write(bin_bytes(sq))
            print(f"  {code}  {src.rsplit('/', 1)[-1]}")
        with open(os.path.join(tmp, "index.json"), "w", encoding="utf-8", newline="\n") as f:
            json.dump({"source": DRIVERS_PAGE, "web": WEB_SIZE, "device": DEV_SIZE,
                       "codes": sorted(found)}, f, indent=1)
            f.write("\n")
        # Every image is good: swap the whole folder in one go.
        if os.path.isdir(out_dir):
            shutil.rmtree(out_dir)
        os.makedirs(os.path.dirname(out_dir), exist_ok=True)
        shutil.move(tmp, out_dir)
    finally:
        if os.path.isdir(tmp):
            shutil.rmtree(tmp)
    return found


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--fixture", help="parse a saved formula1.com drivers page instead of fetching it")
    ap.add_argument("--drivers", help="saved Jolpica drivers/driverStandings JSON instead of fetching it")
    ap.add_argument("--images", help="folder of saved images (named like the URL's last part) for offline runs")
    ap.add_argument("--out", default=OUT_DIR)
    ap.add_argument("--publish", action="store_true", help="git commit & push if changed")
    ap.add_argument("--dry-run", action="store_true", help="write to a temp folder, don't publish")
    args = ap.parse_args()

    try:
        if args.fixture:
            with open(args.fixture, encoding="utf-8") as f:
                html = f.read()
        else:
            html = fetch_page(DRIVERS_PAGE)
        if args.drivers:
            with open(args.drivers, encoding="utf-8") as f:
                drivers = jolpica_drivers(json.load(f))
        else:
            drivers = jolpica_drivers(fetch_json(JOLPICA_DRIVERS))
        if args.images:
            def get_image(src):
                with open(os.path.join(args.images, src.rsplit("/", 1)[-1]), "rb") as f:
                    return f.read()
        else:
            get_image = fetch_image
        out = tempfile.mkdtemp(prefix="jm01dry-") if args.dry_run else args.out
        found = build(html, drivers, get_image, os.path.join(out, "v1") if args.dry_run else out)
    except Exception as e:  # noqa: BLE001 — any failure keeps the published photos
        print(f"NOT updating driver photos: {e}")
        return 1

    print(f"{len(found)} photos written to {out}")
    if args.publish and not args.dry_run:
        import generate
        generate.publish(REPO, os.path.dirname(args.out), generate.load_json(os.path.join(HERE, "config.json")) or {},
                         message="drivers: update photos from formula1.com")
    return 0


if __name__ == "__main__":
    sys.exit(main())
