#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Junta PNGs cuadrados en un .ico (cada imagen va como PNG adentro, que Windows acepta desde Vista).

    ico.py salida.ico 16.png 32.png 48.png 256.png
"""
import struct
import sys


def lado(png):
    if png[:8] != b"\x89PNG\r\n\x1a\n":
        sys.exit("no es un PNG")
    return struct.unpack(">I", png[16:20])[0]


def main():
    salida, pngs = sys.argv[1], [open(r, "rb").read() for r in sys.argv[2:]]
    cab = struct.pack("<HHH", 0, 1, len(pngs))
    off = 6 + 16 * len(pngs)
    dirs = b""
    for p in pngs:
        n = lado(p)
        dirs += struct.pack("<BBBBHHII", n % 256, n % 256, 0, 0, 1, 32, len(p), off)
        off += len(p)
    with open(salida, "wb") as f:
        f.write(cab + dirs + b"".join(pngs))


if __name__ == "__main__":
    main()
