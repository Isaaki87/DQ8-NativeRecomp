#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
# Copyright (c) 2026 DQ8 Native Recomp contributors
"""Compara el dibujo de la grafica con la referencia por software, que calcula el GS pixel a pixel (OOMPH F4).

  python tools/lab60/referencia.py CARPETA [--casos software:4,vulkan:4,...] [--cada 60] [--campos 900] [--lab EXE] escena...

Cada caso es API:escala en cuartos. «software» hace falta la primera vez; despues se reutiliza. A mas de x1 se reduce por areas antes de comparar.
Las imagenes tienen datos del juego: CARPETA debe quedar fuera de Git."""
import argparse
import json
import subprocess
import sys
import time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
from escalas import RAIZ, lee, reduce  # noqa: E402


def dibuja(escena, api, q, a, banco):
    d, p, o = banco[escena], RAIZ / "partidas/pruebas", a.carpeta / escena / f"{api}-{q}"
    if api == "software" and (o.parent / "software.hecho").exists():
        return escena, api, q, 0, 0.0, ""
    o.mkdir(parents=True, exist_ok=True)
    orden = [str(a.lab), "--elf", str(RAIZ / "generated/SLES_539.74.elf"), "--iso", str(RAIZ / "ISO/DQVIII.iso"), "--parar", str(min(d["hasta"], d["desde"] + a.campos)),
             "--estado", str(p / d["estado"]), "--tarjeta", str(p / d["tarjeta"]), "--mando", str(RAIZ / "tools/sagetest/banco" / d["mando"]), "--vu1", "1", "--fotogramas", f"{a.cada}:{o.as_posix()}"]
    if api != "software":
        orden += ["--gs", api, "--escala", q]
    t = time.time()
    r = subprocess.run(orden, cwd=RAIZ, capture_output=True, text=True, encoding="utf-8", errors="replace")
    if api == "software" and not r.returncode:
        (o.parent / "software.hecho").write_text("")
    return escena, api, q, r.returncode, time.time() - t, r.stderr[-300:] if r.returncode else ""


def numero(f):
    return int(f.stem.split("_")[-1])


def compara(carpeta, escena):
    base = carpeta / escena / "software-4"
    for d in sorted((carpeta / escena).iterdir()):
        if d == base or not d.is_dir():
            continue
        filas = []
        otras = {numero(f): f for f in d.iterdir()}
        for f in sorted(base.iterdir()):
            if numero(f) not in otras:
                continue
            x, y = lee(f), lee(otras[numero(f)])
            if y.shape[0] != y.shape[1]:
                continue
            if y.shape[1] != x.shape[1]:
                y = reduce(y, x.shape[1])
            if x.shape[0] == 508:  # el runtime empieza cuatro lineas mas abajo
                y = y[4:]
            z = np.abs(x - y).max(2)
            filas.append((100 * (z > 8).mean(), z.mean(), z.max(), 100 * (z > 0).mean(), numero(f)))
        if filas:
            peor = max(filas)
            print(f"{escena:14} {d.name:12} {len(filas):2} imagenes; mas de 8 niveles: media {np.mean([x[0] for x in filas]):7.3f} %, peor {peor[0]:7.3f} % en {peor[4]}; "
                  f"error medio {np.mean([x[1] for x in filas]):.3f}, maximo {max(x[2] for x in filas):.0f}; distintos {np.mean([x[3] for x in filas]):.3f} %", flush=True)


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("carpeta", type=Path)
    p.add_argument("escenas", nargs="+")
    p.add_argument("--casos", default="software:4,vulkan:4")
    p.add_argument("--cada", type=int, default=60)
    p.add_argument("--campos", type=int, default=900)
    p.add_argument("--a-la-vez", type=int, default=5)
    p.add_argument("--lab", type=Path, default=RAIZ / "build/bin/alchemy_lab.exe")
    p.add_argument("--solo-comparar", action="store_true")
    a = p.parse_args()
    banco = json.loads((RAIZ / "tools/sagetest/banco/banco.json").read_text(encoding="utf-8"))
    if not a.solo_comparar:
        with ThreadPoolExecutor(a.a_la_vez) as grupo:
            for r in grupo.map(lambda c: dibuja(*c, a, banco), [(e, *c.split(":")) for c in a.casos.split(",") for e in a.escenas]):
                if r[3]:
                    print("FALLA", *r, flush=True)
                elif r[4]:
                    print(f"{r[0]} {r[1]}:{r[2]} {r[4]:.0f} s", flush=True)
    for e in a.escenas:
        compara(a.carpeta, e)


if __name__ == "__main__":
    main()
