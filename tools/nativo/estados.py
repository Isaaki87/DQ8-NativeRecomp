#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Une las listas de estados de dibujo que deja la caché de sombreadores y escribe la que lleva el producto.

    python tools/nativo/estados.py cache/shaders [OTRA_CACHE...]      # une también con la ya guardada

Un estado dice cómo se dibuja (formato, mezcla, prueba de profundidad, filtro): 33 números. No hay direcciones, texturas, textos ni nada
más del juego, y se comprueba: un valor fuera de lo que admite su campo detiene el programa."""
import re
import struct
import sys
from pathlib import Path

RAIZ = Path(__file__).resolve().parents[2]
SALIDA = RAIZ / "src/gfx/estados_graficos.inc"
REGLAS = RAIZ / "external/irongs/src/core2/core2_draw_rules.hpp"
PALABRAS = 33
MARCAS = (b"GT4VARS1", b"IG12VAR1", b"IG11VAR1")
PLANOS = {0, 0x80000000, 0xC0000000}  # con orden, sin orden, y sin orden con efecto


def palabra(w):  # la última: una de esas, o la mezcla fija de la gráfica: marca, 4 + 4 canales y una de 10 mezclas
    return w in PLANOS or (w & 1 and w >> 1 & 0xFF and w >> 9 <= 10)


def lee(p):
    b = p.read_bytes()
    marca, _, ancho, n = struct.unpack_from("<8sQII", b)
    if marca not in MARCAS or ancho != PALABRAS or len(b) != 24 + n * 4 * PALABRAS:
        sys.exit(f"{p}: no es una lista de estados de este motor")
    return [struct.unpack_from(f"<{PALABRAS}I", b, 24 + i * 4 * PALABRAS) for i in range(n)]


def comprueba(k):
    if any(v > 7 for v in k[:30]) or k[31] > 7 or not palabra(k[32]):
        sys.exit(f"un estado se sale de sus campos: {[hex(v) for v in k]}")


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    if f"kSpecFieldCount = {PALABRAS - 3};" not in REGLAS.read_text(encoding="utf-8"):
        sys.exit("el motor ha cambiado los campos de un estado: revisa este programa")
    todos = {}
    if SALIDA.exists():
        for fila in re.findall(r"^([0-9a-fx,]+),$", SALIDA.read_text(encoding="utf-8"), re.M):
            todos.setdefault(tuple(int(v, 16) for v in fila.split(",")))
    for carpeta in map(Path, sys.argv[1:]):
        for p in (carpeta / "variants.bin", carpeta / "dx11/variants.bin", carpeta / "dx12/variants.bin"):
            if p.exists():
                antes = len(todos)
                for k in lee(p):
                    todos.setdefault(k)
                print(f"{p}: {len(todos) - antes} nuevos")
    for k in todos:
        comprueba(k)
    filas = "".join(",".join(f"0x{v:x}" for v in k) + ",\n" for k in sorted(todos))
    SALIDA.write_text("// Generado por tools/nativo/estados.py. Estados de dibujo: modos de la gráfica, nada del juego.\n" + filas, encoding="utf-8", newline="\n")
    print(f"{len(todos)} estados, {len(todos) * 4 * PALABRAS / 1000:.1f} KB en el programa")


if __name__ == "__main__":
    main()
