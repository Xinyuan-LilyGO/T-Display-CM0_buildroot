#!/usr/bin/env python3
"""Stitch a small standard PNG tile mosaic without third-party packages."""

from pathlib import Path
import binascii
import struct
import zlib


def png_decode(path: Path):
    data = path.read_bytes()
    assert data[:8] == b"\x89PNG\r\n\x1a\n"
    pos = 8
    width = height = depth = color_type = None
    palette = []
    alpha = []
    compressed = bytearray()
    while pos < len(data):
        length = struct.unpack(">I", data[pos:pos + 4])[0]
        kind = data[pos + 4:pos + 8]
        chunk = data[pos + 8:pos + 8 + length]
        pos += 12 + length
        if kind == b"IHDR":
            width, height, depth, color_type, _, _, _ = struct.unpack(">IIBBBBB", chunk)
        elif kind == b"PLTE":
            palette = [tuple(chunk[i:i + 3]) for i in range(0, len(chunk), 3)]
        elif kind == b"tRNS":
            alpha = list(chunk)
        elif kind == b"IDAT":
            compressed.extend(chunk)
        elif kind == b"IEND":
            break
    assert depth == 8 and color_type == 3, (path, depth, color_type)
    raw = zlib.decompress(compressed)
    stride = width
    rows = []
    previous = bytearray(stride)
    cursor = 0
    for _ in range(height):
        filter_type = raw[cursor]
        cursor += 1
        current = bytearray(raw[cursor:cursor + stride])
        cursor += stride
        for i in range(stride):
            left = current[i - 1] if i else 0
            up = previous[i]
            up_left = previous[i - 1] if i else 0
            if filter_type == 1:
                current[i] = (current[i] + left) & 255
            elif filter_type == 2:
                current[i] = (current[i] + up) & 255
            elif filter_type == 3:
                current[i] = (current[i] + ((left + up) // 2)) & 255
            elif filter_type == 4:
                p = left + up - up_left
                pa, pb, pc = abs(p - left), abs(p - up), abs(p - up_left)
                predictor = left if pa <= pb and pa <= pc else up if pb <= pc else up_left
                current[i] = (current[i] + predictor) & 255
            elif filter_type != 0:
                raise ValueError(f"unsupported PNG filter {filter_type}")
        rows.append(bytes(sum((palette[index] for index in current), ())))
        previous = current
    return width, height, rows


def chunk(kind, payload):
    return struct.pack(">I", len(payload)) + kind + payload + struct.pack(">I", binascii.crc32(kind + payload) & 0xffffffff)


def png_encode(path: Path, width: int, height: int, rows):
    raw = b"".join(b"\0" + row for row in rows)
    header = struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)
    path.write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) + chunk(b"IDAT", zlib.compress(raw, 6)) + chunk(b"IEND", b""))


def main():
    root = Path(r"D:\ai_pro\ai_lvgl_opt\release\meshtastic-map-shenzhen")
    zoom = 12
    x0, x1 = 3341, 3352
    y0, y1 = 1779, 1786
    tile_size = 256
    tiles = {}
    for x in range(x0, x1 + 1):
        for y in range(y0, y1 + 1):
            path = root / str(zoom) / str(x) / f"{y}.png"
            if path.exists():
                tiles[(x, y)] = png_decode(path)
    width = (x1 - x0 + 1) * tile_size
    height = (y1 - y0 + 1) * tile_size
    canvas = [bytearray(width * 3) for _ in range(height)]
    for (x, y), (tw, th, rows) in tiles.items():
        for row_index, row in enumerate(rows):
            start = (y - y0) * tile_size + row_index
            offset = (x - x0) * tile_size * 3
            canvas[start][offset:offset + len(row)] = row
    out = root.parent / "shenzhen-map-preview-z12.png"
    png_encode(out, width, height, canvas)
    print(out, width, height, len(tiles))


if __name__ == "__main__":
    main()
