#!/usr/bin/env python3
"""Download a bounded OSM raster tile set for the Meshtastic LVGL map page.

The output follows the application's z/x/y.png layout. Keep the requested
bounding box and zoom range focused; this script deliberately uses a small
worker pool and a descriptive User-Agent.
"""

from __future__ import annotations

import argparse
import math
import os
import time
from concurrent.futures import ThreadPoolExecutor, as_completed
from pathlib import Path
from urllib.error import HTTPError, URLError
from urllib.request import Request, urlopen


DEFAULT_BBOX = (113.70, 22.38, 114.65, 22.92)  # Shenzhen plus a small buffer
DEFAULT_SERVER = "https://tile.openstreetmap.de"
USER_AGENT = "Meshtastic-LVGL-offline-map-builder/1.0"


def tile_xy(lon: float, lat: float, zoom: int) -> tuple[int, int]:
    world = 1 << zoom
    lat = max(-85.05112878, min(85.05112878, lat))
    x = int((lon + 180.0) / 360.0 * world)
    y = int((1.0 - math.asinh(math.tan(math.radians(lat))) / math.pi) / 2.0 * world)
    return max(0, min(world - 1, x)), max(0, min(world - 1, y))


def tiles_for_bbox(bbox: tuple[float, float, float, float], zoom: int):
    west, south, east, north = bbox
    x1, y2 = tile_xy(west, south, zoom)
    x2, y1 = tile_xy(east, north, zoom)
    for x in range(min(x1, x2), max(x1, x2) + 1):
        for y in range(min(y1, y2), max(y1, y2) + 1):
            yield zoom, x, y


def download_one(item, root: Path, server: str, retries: int = 4):
    zoom, x, y = item
    target = root / str(zoom) / str(x) / f"{y}.png"
    if target.exists() and target.stat().st_size > 512:
        return "cached", item, target.stat().st_size
    target.parent.mkdir(parents=True, exist_ok=True)
    url = f"{server.rstrip('/')}/{zoom}/{x}/{y}.png"
    last_error = "unknown error"
    for attempt in range(retries):
        try:
            request = Request(url, headers={"User-Agent": USER_AGENT})
            with urlopen(request, timeout=30) as response:
                payload = response.read()
            if not payload.startswith(b"\x89PNG"):
                raise ValueError("server did not return a PNG")
            temp = target.with_suffix(".tmp")
            temp.write_bytes(payload)
            temp.replace(target)
            return "downloaded", item, len(payload)
        except HTTPError as error:
            if error.code == 404:
                # Empty edge tiles are valid for a bounded extract. The LVGL
                # map view renders them as its background color.
                return "missing", item, 0
            last_error = str(error)
            time.sleep(1.5 * (attempt + 1))
        except (URLError, TimeoutError, OSError, ValueError) as error:
            last_error = str(error)
            time.sleep(1.5 * (attempt + 1))
    return f"failed: {last_error}", item, 0


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--min-zoom", type=int, default=10)
    parser.add_argument("--max-zoom", type=int, default=15)
    parser.add_argument("--server", default=DEFAULT_SERVER)
    parser.add_argument("--workers", type=int, default=4)
    parser.add_argument("--west", type=float, default=DEFAULT_BBOX[0])
    parser.add_argument("--south", type=float, default=DEFAULT_BBOX[1])
    parser.add_argument("--east", type=float, default=DEFAULT_BBOX[2])
    parser.add_argument("--north", type=float, default=DEFAULT_BBOX[3])
    args = parser.parse_args()
    if not (0 <= args.min_zoom <= args.max_zoom <= 18):
        parser.error("zoom must satisfy 0 <= min-zoom <= max-zoom <= 18")
    args.output.mkdir(parents=True, exist_ok=True)
    bbox = (args.west, args.south, args.east, args.north)
    jobs = [item for zoom in range(args.min_zoom, args.max_zoom + 1) for item in tiles_for_bbox(bbox, zoom)]
    print(f"Downloading {len(jobs)} tiles for bbox={bbox}, zoom={args.min_zoom}..{args.max_zoom}")
    completed = 0
    downloaded_bytes = 0
    failures = []
    with ThreadPoolExecutor(max_workers=max(1, min(args.workers, 8))) as pool:
        futures = [pool.submit(download_one, item, args.output, args.server) for item in jobs]
        for future in as_completed(futures):
            status, item, size = future.result()
            completed += 1
            downloaded_bytes += size
            if status.startswith("failed"):
                failures.append((item, status))
            if completed % 100 == 0 or completed == len(jobs):
                print(f"{completed}/{len(jobs)}  downloaded={downloaded_bytes / 1048576:.1f} MiB  failures={len(failures)}", flush=True)
    if failures:
        print("Failed tiles:")
        for item, error in failures[:20]:
            print(f"  {item}: {error}")
        return 1
    print(f"Done: {downloaded_bytes / 1048576:.1f} MiB downloaded")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
