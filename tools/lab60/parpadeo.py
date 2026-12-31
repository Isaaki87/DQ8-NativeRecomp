#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
# Copyright (c) 2026 DQ8 Native Recomp contributors
"""Busca pixeles que parpadean (OOMPH F4): en tres imagenes seguidas del juego, los que cambian en la del medio y vuelven. Usa las carpetas
de referencia.py con --cada 2 (el juego dibuja una imagen cada dos campos).

  python tools/lab60/parpadeo.py CARPETA escena... [--mapa F.png]"""
import argparse
from pathlib import Path

import numpy as np

from escalas import lee, reduce


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("carpeta", type=Path), p.add_argument("escenas", nargs="+"), p.add_argument("--mapa")
    a = p.parse_args()
    filas = []
    for e in a.escenas:
        fila = []
        for d in sorted((a.carpeta / e).glob("*-*"), key=lambda x: int(x.name.split("-")[1])):
            im = [lee(f) for f in sorted(d.iterdir())]
            im = [im[0]] + [y for x, y in zip(im, im[1:]) if (x != y).any()]  # sin repetidas
            suma = np.zeros(im[0].shape[:2])
            for x, y, z in zip(im, im[1:], im[2:]):
                suma += (np.abs(x - z).max(2) < 12) & (np.minimum(np.abs(y - x).max(2), np.abs(y - z).max(2)) > 32)
            n = max(1, len(im) - 2)
            print(f"{e:14} {d.name:10} {len(im):3} imagenes distintas; parpadea el {100 * suma.mean() / n:.4f} % por imagen", flush=True)
            m = reduce(np.repeat(np.clip(suma * 1.0, 0, 9)[..., None], 3, 2), 512)
            fila += [im[-1] if im[-1].shape[0] == 512 else reduce(im[-1], 512), np.clip(m * 80, 0, 255)]
        filas.append(np.concatenate(fila, 1))
    if a.mapa:
        from PIL import Image
        Image.fromarray(np.concatenate(filas)[::2, ::2].astype("uint8")).save(a.mapa)


if __name__ == "__main__":
    main()
