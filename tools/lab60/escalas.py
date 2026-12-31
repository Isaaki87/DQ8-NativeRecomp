#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
# Copyright (c) 2026 DQ8 Native Recomp contributors
"""Calidad de las escalas internas (OOMPH F4): dibuja escenas del banco a varias escalas y API y las compara.

  python tools/lab60/escalas.py CARPETA [--casos 4:vulkan,6:vulkan,...] [--lab EXE] escena...

Las escalas van en cuartos: 4 es x1, 6 es x1.5, 12 es x3. Siempre hacen falta 4:vulkan y 8:vulkan. Las imagenes tienen datos del
juego: CARPETA debe quedar fuera de Git. «fuera» es la parte de la imagen que no esta entre lo que ensenan x1 y x2, con 16 niveles y un
pixel de margen: senala rayas y restos, no los juzga. El bloque es el sitio de 16x16 con mas pixeles asi, para mirarlo."""
import argparse
import json
import os
import re
import subprocess
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import numpy as np

RAIZ = Path(__file__).resolve().parent.parent.parent


def dibuja(caso, sitio, lab, banco):
    escena, q, api = caso
    d, p, o = banco[escena], RAIZ / "partidas/pruebas", sitio / escena / f"{api}-{q}"
    o.mkdir(parents=True, exist_ok=True)
    fin = min(d["hasta"], d["desde"] + 900)
    r = subprocess.run([str(lab), "--elf", str(RAIZ / "generated/SLES_539.74.elf"), "--iso", str(RAIZ / "ISO/DQVIII.iso"), "--parar", str(fin),
                        "--estado", str(p / d["estado"]), "--tarjeta", str(p / d["tarjeta"]), "--mando", str(RAIZ / "tools/sagetest/banco" / d["mando"]),
                        "--vu1", "1", "--gs", api, "--escala", q, "--fotogramas", f"100:{o.as_posix()}"],
                       cwd=RAIZ, capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=1200)
    return caso, r.returncode, (re.findall(r"\bee=(\w+)", r.stdout) or ["-"])[-1]


def lee(ruta):
    _, lados, _, datos = Path(ruta).read_bytes().split(b"\n", 3)
    w, h = map(int, lados.split())
    return np.frombuffer(datos, np.uint8).reshape(h, w, 3).astype(np.float32)


def reduce(a, n):
    """Media exacta por areas a n x n."""
    for eje in (0, 1):
        a = np.moveaxis(a, eje, 0)
        m = a.shape[0]
        suma = np.concatenate([np.zeros((1, *a.shape[1:])), np.cumsum(a, 0, dtype=np.float64)])
        borde = np.arange(n + 1) * m / n
        i = np.minimum(borde.astype(int), m - 1)
        f = (borde - i)[:, None, None]
        v = suma[i] * (1 - f) + suma[i + 1] * f
        a = np.moveaxis((v[1:] - v[:-1]) * n / m, 0, eje)
    return a


def extremo(x, f):
    for eje in (0, 1):
        x = np.moveaxis(x, eje, 0)
        p = np.concatenate([x[:1], x, x[-1:]])
        x = np.moveaxis(f(f(p[:-2], p[1:-1]), p[2:]), 0, eje)
    return x


def compara(sitio, escena):
    filas = {}
    for foto in sorted(p.name for p in (sitio / escena / "vulkan-4").iterdir()):
        img = {d.name: lee(d / foto) for d in (sitio / escena).iterdir() if (d / foto).exists()}
        if "vulkan-8" not in img:
            continue
        n = img["vulkan-4"].shape[0]
        x1, x2 = img["vulkan-4"], reduce(img["vulkan-8"], n)
        bajo, alto = extremo(np.minimum(x1, x2), np.minimum) - 16, extremo(np.maximum(x1, x2), np.maximum) + 16
        for d, a in img.items():
            api, q = d.split("-")
            if api != "vulkan":
                if f"vulkan-{q}" in img:
                    dif = abs(a - img[f"vulkan-{q}"]).max(2)
                    filas.setdefault(d, []).append((dif.max(), 100 * (dif > 0).mean()))
            elif q not in ("4", "8"):
                r = reduce(a, n)
                fuera = ((r < bajo) | (r > alto)).any(2)
                k = n // 16
                bloques = fuera[:k * 16, :k * 16].reshape(k, 16, k, 16).sum((1, 3))
                filas.setdefault(d, []).append((bloques.max(), 100 * fuera.mean(), foto, (int(np.argmax(bloques) % k * 16), int(np.argmax(bloques) // k * 16))))
    for d, t in sorted(filas.items()):
        peor = max(t, key=lambda x: x[0])
        if d.startswith("vulkan"):
            print(f"{escena:14} {d:10} fuera {np.mean([x[1] for x in t]):.3f} %, el peor {max(x[1] for x in t):.3f} %; bloque {peor[0]}/256 en {peor[2]} {peor[3]}")
        else:
            print(f"{escena:14} {d:10} contra Vulkan: maximo {peor[0]:.0f}, pixeles distintos {np.mean([x[1] for x in t]):.4f} %")


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("carpeta", type=Path)
    p.add_argument("escenas", nargs="+")
    p.add_argument("--casos", default="4:vulkan,5:vulkan,6:vulkan,7:vulkan,8:vulkan,12:vulkan")
    p.add_argument("--lab", type=Path, default=RAIZ / "build/bin/alchemy_lab.exe")
    p.add_argument("--solo-comparar", action="store_true")
    a = p.parse_args()
    banco = json.loads((RAIZ / "tools/sagetest/banco/banco.json").read_text(encoding="utf-8"))
    banco = banco.get("escenas", banco)
    if not a.solo_comparar:
        casos = [(e, *c.split(":")) for e in a.escenas for c in a.casos.split(",")]
        with ThreadPoolExecutor(min(5, os.cpu_count() or 1)) as grupo:
            for caso, salida, ee in grupo.map(lambda c: dibuja(c, a.carpeta, a.lab, banco), casos):
                print(*caso, "salida", salida, "ee", ee, flush=True)
    for e in a.escenas:
        compara(a.carpeta, e)


if __name__ == "__main__":
    main()
