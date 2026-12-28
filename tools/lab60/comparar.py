#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Compara con el PAL original el Modo PC, con cada limite, y el camino descartado de forzar el juego (docs/CADENCIA_60.md).

    python tools/lab60/comparar.py SALIDA.json NOMBRE=ESTADO:DESDE:CAMPOS[:MANDO]... [--tarjeta F] [--modos 30,40,50,60,intervalo] [--cada 25]

ESTADO puede ser `-` (arranque). Mismo estado y mismo mando en todos los modos.
  30 a 60    --cadencia N: la simulacion no se toca. Se exige lo mismo que el original en cada punto: huellas de todo el estado de la
             consola menos la memoria del GS y los restos en el bufer de salida del VU1 (se anotan aparte), sonido muestra a muestra y lecturas de disco con su instante.
  intervalo  --forzar: el juego avanza cada campo en vez de cada dos. Se mide que cambia de velocidad.
Son pruebas de comportamiento, no de tiempo: van en paralelo."""
import argparse
import hashlib
import json
import struct
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
INTERVAL = "3e0298>270>24"
PROBES = ["3a0788>a8", "3a0788>ac", "3e0290", "40f6e0", "40f6e8", "bff8e4", INTERVAL]  # azar (64 bits), imagenes, heroe x/z, animacion
LCG, MASK = 0x5851F42D4C957F2D, 2**64 - 1


def number(word):
    return struct.unpack("<f", struct.pack("<I", word))[0]


def run(a, scene, mode, tmp):
    name, state, start, fields, pad = scene
    base = Path(tmp) / f"{name}_{mode}"
    f = {k: f"{base}.{k}" for k in ("huellas", "wav", "lecturas", "sonda")}
    cmd = [str(ROOT / "build/bin/alchemy_lab.exe"), "--elf", "generated/SLES_539.74.elf", "--iso", "ISO/DQVIII.iso", "--cpu", "avx2", "--vu1", "1", "--gs", "d3d12",
           "--parar", str(start + fields), "--huellas", f"{a.cada}:{f['huellas']}", "--audio", f["wav"], "--lecturas", f["lecturas"], "--sonda", f["sonda"],
           "--direcciones", ",".join(PROBES)]
    cmd += [] if state == "-" else ["--estado", state]
    cmd += ["--mando", pad] if pad else []
    cmd += ["--tarjeta", a.tarjeta] if a.tarjeta else []
    cmd += ["--cadencia", mode, "--huella-imagenes", "1"] if mode.isdigit() else ["--forzar", INTERVAL + "=1"] if mode == "intervalo" else []
    q = subprocess.run(cmd, cwd=ROOT, capture_output=True, text=True, errors="replace", timeout=600)
    if q.returncode:
        raise SystemExit(f"{name} {mode}: {q.stderr[-400:]}")
    rows = []
    for line in Path(f["huellas"]).read_text().splitlines():
        n, *rest = line.split()
        rows.append((int(n), dict(x.split("=", 1) for x in rest)))
    wav = Path(f["wav"]).read_bytes()
    return {"huellas": rows, "audio": hashlib.sha256(wav).hexdigest(), "audio_s": round(len(wav) / 4 / 48000, 2),
            "lecturas": hashlib.sha256(Path(f["lecturas"]).read_bytes()).hexdigest(), "n_lecturas": len(Path(f["lecturas"]).read_text().splitlines()),
            "sonda": [[int(l.split()[0])] + [int(x, 16) for x in l.split()[1:]] for l in Path(f["sonda"]).read_text().splitlines()],
            "cadencia": next((dict(x.split("=") for x in l.split()[1:]) for l in q.stdout.splitlines() if l.startswith("cadencia ")), None),
            "voces": next(l for l in q.stdout.splitlines() if l.startswith("voces_iniciadas")).split()[0].split("=")[1]}


def speeds(r):
    """Cuanto avanza cada cosa por segundo de juego (50 campos)."""
    rows = [x for x in r["sonda"][3:] if x[1] or x[2]]
    if len(rows) < 10:
        return {}
    seconds, rolls, path = (rows[-1][0] - rows[0][0]) / 50, 0, 0.0
    state = rows[0][1] | rows[0][2] << 32
    for p, q in zip(rows, rows[1:]):
        want = q[1] | q[2] << 32
        for _ in range(100000):
            if state == want:
                break
            state, rolls = (state * LCG + 1) & MASK, rolls + 1
        else:
            state, rolls = want, rolls  # otra semilla
        step = ((number(q[4]) - number(p[4])) ** 2 + (number(q[5]) - number(p[5])) ** 2) ** .5
        path += step if step < 20 else 0
    return {"imagenes_del_juego_s": round((rows[-1][3] - rows[0][3]) / seconds, 1), "azar_s": round(rolls / seconds, 1), "heroe_recorrido_s": round(path / seconds, 2),
            "intervalo": sorted({x[7] for x in rows}), "voces": int(r["voces"])}


def main():
    p = argparse.ArgumentParser()
    p.add_argument("salida")
    p.add_argument("escenas", nargs="+")
    p.add_argument("--tarjeta")
    p.add_argument("--modos", default="60,intervalo")
    p.add_argument("--cada", type=int, default=25)
    a = p.parse_args()
    scenes = []
    for text in a.escenas:
        name, rest = text.split("=", 1)
        drive, rest = (rest[:2], rest[2:]) if rest[0].isalpha() and rest[1:2] == ":" else ("", rest)
        f = rest.split(":")
        scenes.append((name, drive + f[0], int(f[1]), int(f[2]), ":".join(f[3:]) or None))
    modes = ["pal"] + a.modos.split(",")
    out, bad = {}, 0
    with tempfile.TemporaryDirectory() as tmp, ThreadPoolExecutor(4) as pool:
        jobs = {(s[0], m): pool.submit(run, a, s, m, tmp) for s in scenes for m in modes}
        got = {k: j.result() for k, j in jobs.items()}
    for name, *_, fields, _ in scenes:
        pal = got[name, "pal"]
        r = out[name] = {"campos": fields, "pal": speeds(pal)}
        for mode in filter(str.isdigit, modes):
            new = got[name, mode]
            where = {k: n for (n, x), (_, y) in zip(pal["huellas"][::-1], new["huellas"][::-1]) for k in x if x[k] != y[k] and k != "gs"}
            left = where.pop("vu", None)
            same = not where and len(pal["huellas"]) == len(new["huellas"]) > 0
            r[mode] = {"estado_identico": same, "puntos_comparados": len(pal["huellas"]), "distinto_desde": where, "restos_en_vu1_desde": left, "sonido_identico": pal["audio"] == new["audio"], "sonido_s": pal["audio_s"],
                       "disco_identico": pal["lecturas"] == new["lecturas"], "lecturas": pal["n_lecturas"], **speeds(new),
                       "cadencia": {k: float(v) for k, v in new["cadencia"].items()}}
            bad += not (same and r[mode]["sonido_identico"] and r[mode]["disco_identico"])
        if "intervalo" in modes:
            r["intervalo"] = {**speeds(got[name, "intervalo"]), "sonido_identico": pal["audio"] == got[name, "intervalo"]["audio"]}
        print(name, json.dumps(r, ensure_ascii=False), flush=True)
    Path(a.salida).write_text(json.dumps(out, indent=1, ensure_ascii=False), encoding="utf-8")
    return bad


if __name__ == "__main__":
    sys.exit(main())
