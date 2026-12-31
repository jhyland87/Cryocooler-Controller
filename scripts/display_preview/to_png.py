"""Turns the raw RGB565 page dumps into PNGs and the combined sheet.

Usage: to_png.py <dump folder> <sheet path>
"""

import pathlib
import struct
import sys
import zlib

WIDTH, HEIGHT = 320, 240
SHEET_PAGES = ("home", "plot", "sys", "imu", "ctrl", "log")
EXTRA_PAGES = ("ctrl_manual",)
SHEET_COLUMNS = 3
SHEET_SCALE = 2


def read_rows(path):
    """Returns the dump as a list of rows of RGB bytes."""
    values = struct.unpack(f"<{WIDTH * HEIGHT}H", path.read_bytes())
    rows = []
    for top in range(0, len(values), WIDTH):
        row = bytearray()
        for value in values[top:top + WIDTH]:
            red, green, blue = value >> 11, (value >> 5) & 0x3F, value & 0x1F
            row += bytes(((red << 3) | (red >> 2), (green << 2) | (green >> 4), (blue << 3) | (blue >> 2)))
        rows.append(bytes(row))
    return rows


def write_png(path, rows):
    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))

    header = struct.pack(">IIBBBBB", len(rows[0]) // 3, len(rows), 8, 2, 0, 0, 0)
    body = zlib.compress(b"".join(b"\0" + row for row in rows), 9)
    path.write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) + chunk(b"IDAT", body) + chunk(b"IEND", b""))


def scale_row(row):
    return b"".join(row[left:left + 3] * SHEET_SCALE for left in range(0, len(row), 3))


def main():
    folder, sheet_path = pathlib.Path(sys.argv[1]), pathlib.Path(sys.argv[2])
    pages = {name: read_rows(folder / f"{name}.rgb565") for name in SHEET_PAGES + EXTRA_PAGES}
    for name, rows in pages.items():
        write_png(folder / f"{name}.png", rows)

    sheet = []
    for first in range(0, len(SHEET_PAGES), SHEET_COLUMNS):
        for parts in zip(*(pages[name] for name in SHEET_PAGES[first:first + SHEET_COLUMNS])):
            sheet += [scale_row(b"".join(parts))] * SHEET_SCALE
    write_png(sheet_path, sheet)


if __name__ == "__main__":
    main()
