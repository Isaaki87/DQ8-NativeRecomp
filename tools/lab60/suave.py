#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
# Copyright (c) 2026 DQ8 Native Recomp contributors
"""Busca efectos mal escalados (OOMPH F4): sombras, halos y desenfoques. Compara cada escala con x1 tras un desenfoque de 8 pixeles nativos,
que borra el detalle nuevo y deja lo que no deberia cambiar. Usa las carpetas de referencia.py.

  python tools/lab60/suave.py CARPETA escena... [--mapa F.png]   el mapa junta, por escena, x1, la escala y la diferencia por 8"""
import argparse
from pathlib import Path

import numpy as np

from escalas import lee, reduce


def suave(a, n=8):
    for eje in (0, 1):
        s = np.cumsum(np.concatenate([np.zeros_like(np.take(a, [0], eje)), a], eje), eje, dtype=np.float64)
        a = (np.take(s, range(n, s.shape[eje]), eje) - np.take(s, range(0, s.shape[eje] - n), eje)) / n
    return a


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("carpeta", type=Path), p.add_argument("escenas", nargs="+"), p.add_argument("--mapa")
    a = p.parse_args()
    filas = []
    for e in a.escenas:
        for d in sorted((a.carpeta / e).glob("vulkan-*"), key=lambda x: int(x.name.split("-")[1])):
            if d.name == "vulkan-4":
                continue
            peor = (0,)
            medias = []
            for f in sorted(d.iterdir()):
                uno = a.carpeta / e / "vulkan-4" / f.name
                if not uno.exists():
                    continue
                x, y = lee(uno), reduce(lee(f), 512)
                z = np.abs(suave(x) - suave(y)).max(2)
                medias.append(z.mean())
                m = np.unravel_index(np.argmax(z), z.shape)
                if z.max() > peor[0]:
                    peor = (z.max(), f.name, (int(m[1]) + 4, int(m[0]) + 4), x, y, z)
            if medias:
                print(f"{e:14} x{int(d.name.split('-')[1]) / 4:<5} media {np.mean(medias):.3f}; peor {peor[0]:.1f} en {peor[1]} {peor[2]}", flush=True)
                if d.name == "vulkan-8" and a.mapa:
                    z = np.zeros((512, 512)); z[4:4 + peor[5].shape[0], 4:4 + peor[5].shape[1]] = peor[5]
                    filas.append(np.concatenate([peor[3], peor[4], np.repeat(np.clip(z * 8, 0, 255)[..., None], 3, 2)], 1))
    if a.mapa:
        from PIL import Image
        Image.fromarray(np.concatenate(filas).astype("uint8")).save(a.mapa)


if __name__ == "__main__":
    main()
