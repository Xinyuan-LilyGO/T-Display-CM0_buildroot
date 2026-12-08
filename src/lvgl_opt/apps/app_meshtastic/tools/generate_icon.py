#!/usr/bin/env python3
"""Render the Meshtastic launcher icon using only the Python standard library."""

from pathlib import Path
import binascii
import struct
import zlib


SCALE = 4
SIZE = 256
W = SIZE * SCALE


def blend(canvas, x, y, color):
    if not (0 <= x < W and 0 <= y < W):
        return
    r, g, b, a = color
    if a == 255:
        canvas[y][x] = color
        return
    old = canvas[y][x]
    alpha = a / 255.0
    canvas[y][x] = tuple(int(old[i] * (1.0 - alpha) + color[i] * alpha) for i in range(3)) + (255,)


def rounded_rect(canvas, x0, y0, x1, y1, radius, color):
    for y in range(y0, y1):
        for x in range(x0, x1):
            dx = max(x0 + radius - x, 0, x - (x1 - radius - 1))
            dy = max(y0 + radius - y, 0, y - (y1 - radius - 1))
            if dx * dx + dy * dy <= radius * radius:
                canvas[y][x] = color


def line(canvas, x0, y0, x1, y1, width, color):
    radius = width / 2.0
    min_x, max_x = int(min(x0, x1) - radius - 1), int(max(x0, x1) + radius + 1)
    min_y, max_y = int(min(y0, y1) - radius - 1), int(max(y0, y1) + radius + 1)
    dx, dy = x1 - x0, y1 - y0
    length2 = dx * dx + dy * dy
    for y in range(max(0, min_y), min(W, max_y + 1)):
        for x in range(max(0, min_x), min(W, max_x + 1)):
            t = 0 if length2 == 0 else max(0, min(1, ((x - x0) * dx + (y - y0) * dy) / length2))
            px, py = x0 + t * dx, y0 + t * dy
            if (x - px) ** 2 + (y - py) ** 2 <= radius * radius:
                canvas[y][x] = color


def png_chunk(kind, payload):
    return struct.pack(">I", len(payload)) + kind + payload + struct.pack(">I", binascii.crc32(kind + payload) & 0xffffffff)


def write_png(path, canvas):
    rows = []
    for y in range(SIZE):
        row = bytearray()
        for x in range(SIZE):
            pixels = [canvas[y * SCALE + sy][x * SCALE + sx] for sy in range(SCALE) for sx in range(SCALE)]
            for channel in zip(*pixels):
                row.append(sum(channel) // len(channel))
        rows.append(b"\0" + bytes(row))
    header = struct.pack(">IIBBBBB", SIZE, SIZE, 8, 6, 0, 0, 0)
    path.write_bytes(b"\x89PNG\r\n\x1a\n" + png_chunk(b"IHDR", header) + png_chunk(b"IDAT", zlib.compress(b"".join(rows), 9)) + png_chunk(b"IEND", b""))


def main():
    transparent = (0, 0, 0, 0)
    canvas = [[transparent for _ in range(W)] for _ in range(W)]
    rounded_rect(canvas, 8 * SCALE, 8 * SCALE, 248 * SCALE, 248 * SCALE, 48 * SCALE, (107, 234, 149, 255))
    green = (14, 107, 70, 255)
    line(canvas, 60 * SCALE, 190 * SCALE, 103 * SCALE, 116 * SCALE, 17 * SCALE, green)
    line(canvas, 103 * SCALE, 190 * SCALE, 148 * SCALE, 111 * SCALE, 17 * SCALE, green)
    line(canvas, 148 * SCALE, 111 * SCALE, 195 * SCALE, 190 * SCALE, 17 * SCALE, green)
    write_png(Path(__file__).resolve().parents[1] / "assets" / "app-meshtastic-256.png", canvas)


if __name__ == "__main__":
    main()
