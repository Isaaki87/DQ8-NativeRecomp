#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Calidad de las imagenes intermedias (docs/CADENCIA_60.md).

    python tools/lab60/imagenes.py SALIDA.json NOMBRE=ESTADO:DESDE:CAMPOS[:MANDO]... [--tarjeta F]

  redibujar   la N-1 dibujada otra vez en su instante, contra la del juego: error medio en niveles de 0 a 255
  verificar   la N-1 reconstruida desde N-2 y N, 80 ms de hueco en vez de 40, contra la del juego; y lo que se falla repitiendo la anterior
  destellos   a 60: % de pixeles fuera del margen que marcan la imagen anterior y la siguiente en un entorno de 7 pixeles
Devuelve 1 si alguna escena pasa de los limites de LIMITS, fijados un poco por encima de lo medido en F7.1.
Las imagenes son del juego: van a una carpeta temporal y se borran."""
import argparse
import json
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import numpy as np

ROOT = Path(__file__).resolve().parents[2]
# La tabla suelta de la ciudad (F7) daba 0,298 % en su peor imagen. En combate hay destellos de magia que aparecen de una imagen a otra.
LIMITS = {"redibujar": ("error_medio", 0.05), "verificar": ("error_medio", 2.0), "destellos": ("peor_imagen_%", 0.1)}
LIMITS_BY_SCENE = {("combate", "destellos"): 1.0}


def load(path):
    head, size, _, data = path.read_bytes().split(b"\n", 3)
    w, h = map(int, size.split())
    return np.frombuffer(data, np.uint8).reshape(h, w, 3).astype(np.int16)


def lab(a, scene, mode, folder):
    name, state, start, fields, pad = scene
    out = Path(folder) / f"{name}_{mode}"
    cmd = [str(ROOT / "build/bin/alchemy_lab.exe"), "--elf", "generated/SLES_539.74.elf", "--iso", "ISO/DQVIII.iso", "--cpu", "avx2", "--vu1", "1", "--gs", "d3d12", "--estado", state,
           "--parar", str(start + fields), "--cadencia", mode, "--imagenes", f"{start + 10}:{start + fields}:{out}", "--registro-imagenes", f"{out}.log"]
    cmd += (["--mando", pad] if pad else []) + (["--tarjeta", a.tarjeta] if a.tarjeta else [])
    subprocess.run(cmd, cwd=ROOT, check=True, capture_output=True)
    return {int(p.stem): p for p in sorted(out.glob("*.ppm"))}, Path(f"{out}.log")


def spread(x, pick):
    """Minimo o maximo en un entorno de 7 pixeles hacia cada lado."""
    for axis in (0, 1):
        for d in (1, 2, 4):
            n = np.moveaxis(x, axis, 0)
            y = n.copy()
            pick(y[d:], n[:-d], out=y[d:])
            pick(y[:-d], n[d:], out=y[:-d])
            x = np.moveaxis(y, 0, axis)
    return x


def pairs(images):
    keys = [k for k in images if k % 2 == 0 and k + 1 in images]
    error, still, before = [], [], None
    for k in keys:
        real, made = load(images[k]), load(images[k + 1])
        error.append(float(np.abs(real - made).mean()))
        if before is not None:
            still.append(float(np.abs(real - before).mean()))
        before = real
    return {"imagenes": len(keys), "error_medio": round(float(np.mean(error)), 3), "error_peor": round(max(error), 2), "error_repitiendo_la_anterior": round(float(np.mean(still)), 2)}


def flashes(made, real, log):
    info = {int(l.split()[0]): (int(l.split()[1]), l.split()[2] == "1") for l in log.read_text().splitlines()}
    keys = sorted(set(made) & set(real))
    first = {}
    for k in keys:
        first.setdefault(info[k][0], k)
    kicks, out = sorted(first), []
    for k in keys:
        i = kicks.index(info[k][0])
        if i + 1 == len(kicks) or not info[k][1]:
            continue
        a, b, m = load(real[k]), load(real[first[kicks[i + 1]]]), load(made[k])
        low, high = spread(np.minimum(a, b), np.minimum) - 24, spread(np.maximum(a, b), np.maximum) + 24
        out.append(float(((m < low) | (m > high)).any(2).mean() * 100))
    return {"intermedias": len(out), "pixeles_fuera_%": round(float(np.mean(out)), 4), "peor_imagen_%": round(max(out), 3)}


def measure(a, scene):
    with tempfile.TemporaryDirectory() as tmp:
        r = {m: pairs(lab(a, scene, m, tmp)[0]) for m in ("redibujar", "verificar")}
        made, log = lab(a, scene, "60", tmp)
        real, _ = lab(a, scene, "repetir", tmp)
        return r | {"destellos": flashes(made, real, log)}


def main():
    p = argparse.ArgumentParser()
    p.add_argument("salida")
    p.add_argument("escenas", nargs="+")
    p.add_argument("--tarjeta")
    a = p.parse_args()
    scenes = []
    for text in a.escenas:
        name, rest = text.split("=", 1)
        drive, rest = (rest[:2], rest[2:]) if rest[1:2] == ":" else ("", rest)
        f = rest.split(":")
        scenes.append((name, drive + f[0], int(f[1]), int(f[2]), ":".join(f[3:]) or None))
    with ThreadPoolExecutor(4) as pool:
        out = dict(zip([s[0] for s in scenes], pool.map(lambda s: measure(a, s), scenes)))
    for n, r in out.items():
        print(n, json.dumps(r, ensure_ascii=False))
    Path(a.salida).write_text(json.dumps(out, indent=1, ensure_ascii=False), encoding="utf-8")
    bad = [f"{n}: {k} {key} {r[k][key]}" for n, r in out.items() for k, (key, top) in LIMITS.items() if r[k][key] > LIMITS_BY_SCENE.get((n, k), top)]
    print("dentro de los limites" if not bad else "FUERA: " + "; ".join(bad))
    return bool(bad)


if __name__ == "__main__":
    sys.exit(main())
