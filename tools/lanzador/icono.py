#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Convierte el PNG maestro del icono en un .ico con los siete tamaños. Necesita Pillow; compilar no lo necesita.

    python tools/lanzador/icono.py recursos/icono.png recursos/icono.ico
    python tools/lanzador/icono.py --propio temas/pergamino/icono.ico      icono provisional, sin recursos ajenos"""
import io
import struct
import sys

from PIL import Image, ImageDraw, ImageFilter

TAMANOS = (16, 24, 32, 48, 64, 128, 256)


def propio():
    n = 1024
    i = Image.new("RGBA", (n, n))
    d = ImageDraw.Draw(i)
    d.rounded_rectangle((8, 8, n - 8, n - 8), 210, fill=(214, 164, 60, 255))
    d.rounded_rectangle((64, 64, n - 64, n - 64), 160, fill=(18, 28, 64, 255))
    d.polygon([(200, 470), (640, 380), (880, 512), (640, 644), (200, 554)], fill=(240, 206, 120, 255))
    d.rounded_rectangle((330, 250, 410, 774), 40, fill=(214, 164, 60, 255))
    d.ellipse((130, 442, 270, 582), fill=(214, 164, 60, 255))
    return i


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    i = propio() if sys.argv[1] == "--propio" else Image.open(sys.argv[1]).convert("RGBA")
    if i.width != i.height:  # sin deformar: se centra en un cuadrado transparente
        n = max(i.size)
        c = Image.new("RGBA", (n, n))
        c.paste(i, ((n - i.width) // 2, (n - i.height) // 2))
        i = c
    imagenes = []
    for t in TAMANOS:
        # Reducir con el alfa premultiplicado evita halos en el borde; en pequeño, un enfoque leve devuelve el contraste a las letras.
        r = i.convert("RGBa").resize((t, t), Image.LANCZOS).convert("RGBA")
        if t <= 48:
            a = r.getchannel("A")
            r = r.convert("RGB").filter(ImageFilter.UnsharpMask(0.6, 90 if t <= 24 else 60, 0)).convert("RGBA")
            r.putalpha(a)
        b = io.BytesIO()
        r.save(b, "PNG")
        if t < 256:  # PNG solo en 256: los demás, en mapa de bits, que es lo que lee cualquier parte de Windows
            px = r.tobytes("raw", "BGRA", 0, -1)
            mascara = bytes(((t + 31) // 32 * 4) * t)
            b = io.BytesIO(struct.pack("<IiiHHIIiiII", 40, t, t * 2, 1, 32, 0, len(px) + len(mascara), 0, 0, 0, 0) + px + mascara)
        imagenes.append(b.getvalue())
    pos = 6 + 16 * len(TAMANOS)
    with open(sys.argv[2], "wb") as f:
        f.write(struct.pack("<HHH", 0, 1, len(TAMANOS)))
        for t, b in zip(TAMANOS, imagenes):
            f.write(struct.pack("<BBBBHHII", t % 256, t % 256, 0, 0, 1, 32, len(b), pos))
            pos += len(b)
        for b in imagenes:
            f.write(b)


if __name__ == "__main__":
    main()
