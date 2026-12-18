#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Genera una imagen PNG de prueba con texto japonés para validar OCR + diccionario en Android."""
import os
import sys
from PIL import Image, ImageDraw, ImageFont

FUENTES = [
    "/usr/share/fonts/noto-cjk/NotoSansCJK-Regular.ttc",
    "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc",
    "/usr/share/fonts/noto-cjk/NotoSansCJK-Medium.ttc",
]


def main():
    if len(sys.argv) < 2:
        sys.exit("uso: prueba-img.py salida.png")
    salida = sys.argv[1]
    os.makedirs(os.path.dirname(salida) or ".", exist_ok=True)
    img = Image.new("RGB", (760, 480), (26, 28, 36))
    draw = ImageDraw.Draw(img)
    fuente_ruta = next((p for p in FUENTES if os.path.exists(p)), None)
    if fuente_ruta:
        f1 = ImageFont.truetype(fuente_ruta, 44, index=0)
        f2 = ImageFont.truetype(fuente_ruta, 36, index=0)
    else:
        f1 = f2 = ImageFont.load_default()
    draw.text((48, 56), "日本語の辞書をテストしています。", fill=(240, 240, 245), font=f1)
    draw.text((48, 140), "昨日おいしいラーメンを食べました。", fill=(220, 232, 248), font=f2)
    img.save(salida, "PNG")


if __name__ == "__main__":
    main()
