#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Programas VU1 del juego a partir del ejecutable del usuario, sin tener que grabarlos jugando.

Cada programa es la memoria del VU1 tal como la deja el juego: trozos de su propio ELF en posiciones fijas. La receta solo guarda posiciones y
tamaños, y la huella para comprobar el resultado: no lleva código del juego.

    python tools/nativo/vu1_receta.py crear  ELF CARPETA vu1_receta.txt     de los grabados con --grabar-vu1
    python tools/nativo/vu1_receta.py montar ELF CARPETA vu1_receta.txt"""
import hashlib
import sys
from pathlib import Path


def crear(elf, carpeta):
    lineas = []
    for f in sorted(carpeta.glob("*.bin")):
        b, i, trozos = f.read_bytes(), 0, []
        while i < len(b):
            if b[i:i + 8] == bytes(8):
                i += 8
                continue
            mejor, p = (0, 0), elf.find(b[i:i + 16])
            while p >= 0:
                n = 16
                while i + n < len(b) and p + n < len(elf) and b[i + n] == elf[p + n]:
                    n += 1
                mejor = max(mejor, (n // 8 * 8, p))
                p = elf.find(b[i:i + 16], p + 1)
            if not mejor[0]:
                sys.exit(f"{f.name}: hay algo en {i:#x} que no está en el ELF")
            trozos.append(f"{i:x}:{mejor[0]:x}:{mejor[1]:x}")
            i += mejor[0]
        lineas.append(f"{f.name} {len(b)} {hashlib.sha256(b).hexdigest()[:32]} {' '.join(trozos)}")
    return "\n".join(["# programa, bytes, SHA-256 (32 cifras) y trozos: destino:bytes:posición en SLES_539.74", *lineas, ""])


def montar(elf, carpeta, receta):
    carpeta.mkdir(parents=True, exist_ok=True)
    n = 0
    for linea in receta.read_text(encoding="utf-8").splitlines():
        if not linea or linea[0] == "#":
            continue
        nombre, bytes_, huella, *trozos = linea.split()
        b = bytearray(int(bytes_))
        for t in trozos:
            a, k, p = (int(x, 16) for x in t.split(":"))
            b[a:a + k] = elf[p:p + k]
        if hashlib.sha256(b).hexdigest()[:32] != huella:
            sys.exit(f"{nombre}: el ELF no da el programa esperado")
        if not (carpeta / nombre).exists():
            (carpeta / nombre).write_bytes(b)
        n += 1
    return n


if __name__ == "__main__":
    if len(sys.argv) != 5 or sys.argv[1] not in ("crear", "montar"):
        sys.exit(__doc__)
    e, c, r = Path(sys.argv[2]).read_bytes(), Path(sys.argv[3]), Path(sys.argv[4])
    if sys.argv[1] == "crear":
        r.write_text(crear(e, c), encoding="utf-8", newline="\n")
    else:
        print("programas VU1:", montar(e, c, r))
