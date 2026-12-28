#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Mide alchemy_lab con GPU desde un estado, sin ritmo, y reparte el tiempo por partes.

    python tools/nativo/rendimiento.py SALIDA.json NOMBRE=ESTADO:DESDE:CAMPOS[:MANDO]... [--api vulkan,d3d12,d3d11] [--hilos 3]
           [--nucleos 0,1,2,4] [--sin-orden 0,1] [--rondas 3] [--escala 4] [--tarjeta F]
           [--exe antes=RUTA,ahora=RUTA] [--cadencia pal,repetir,60]

El juego dibuja en uno de cada dos campos: un campo suelto engana. Las cifras son de campos emparejados, divididas entre dos: 20 ms es
la velocidad de juego. `nucleos` limita el proceso a N nucleos fisicos distintos, un hilo en cada uno; 0 no limita.
`exe` compara binarios en rondas alternas: es la unica comparacion valida entre versiones, porque la maquina cambia de un dia a otro.
`cadencia` compara el modo de laboratorio a 60 imagenes (docs/CADENCIA_60.md) con el normal, `pal`.
La primera ejecucion de cada caso compila shaders: se hace una de calentamiento que no cuenta."""
import argparse
import ctypes
import json
import os
import subprocess
import sys
import tempfile
import threading
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
COLUMNS = ["iop", "spu2", "vu0", "vu1", "gs_cpu", "presentar_cpu", "gpu", "espera_gpu", "espera_emulacion", "espera_render", "vu1_ocioso", "pixeles_leidos",
           "bytes_textura"]
WARMUP = 40  # campos tras cargar el estado


def percentile(values, p):
    values = sorted(values)
    return values[min(len(values) - 1, int(p / 100 * len(values)))]


def gpu_state():
    try:
        out = subprocess.run(["nvidia-smi", "--query-gpu=clocks.gr,utilization.gpu,power.draw", "--format=csv,noheader,nounits"],
                             capture_output=True, text=True, timeout=5, creationflags=0x08000000).stdout.split(",")
        return [float(x) for x in out]
    except (OSError, ValueError, subprocess.TimeoutExpired):
        return None


def run(a, scene, api, cores, unordered, exe, rate):
    state, start, fields, pad = scene
    with tempfile.TemporaryDirectory() as tmp:
        times = Path(tmp) / "t"
        cmd = [exe, "--elf", "generated/SLES_539.74.elf", "--iso", "ISO/DQVIII.iso", "--cpu", "avx2", "--vu1", "1",
               "--gs", api, "--hilos", str(a.hilos), "--escala", str(a.escala), "--estado", state, "--parar", str(start + fields), "--tiempos", str(times)]
        if a.tarjeta:
            cmd += ["--tarjeta", a.tarjeta]
        if rate != "pal":
            cmd += ["--cadencia", rate]
        if pad:
            cmd += ["--mando", pad]
        env = dict(os.environ, **({"COREGS_HW_INTERLOCK": "0"} if unordered else {}))
        q = subprocess.Popen(cmd, cwd=ROOT, env=env, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True, errors="replace")
        if cores:
            ctypes.windll.kernel32.SetProcessAffinityMask(ctypes.c_void_p(int(q._handle)), ctypes.c_size_t(sum(1 << 2 * i for i in range(cores))))
        clocks, done = [], threading.Event()

        def sample():
            while not done.wait(0.5):
                if (s := gpu_state()):
                    clocks.append(s)
        t = threading.Thread(target=sample)
        t.start()
        out, _ = q.communicate(timeout=900)
        done.set(), t.join()
        if q.returncode:
            raise SystemExit(f"fallo {api}: {out[-400:]}")
        rows = [list(map(float, l.split())) for l in times.read_text().splitlines()]
        return rows, clocks


def summary(rounds):
    pairs, parts, n, clocks = [], [0.0] * len(COLUMNS), 0, []
    for rows, c in rounds:
        rows = rows[WARMUP:]
        ms = [r[1] for r in rows]
        pairs += [(ms[i] + ms[i + 1]) / 2 for i in range(1, len(ms) - 1, 2)]
        for i in range(len(COLUMNS)):
            parts[i] += rows[-1][2 + i] - rows[0][2 + i]
        n += len(rows) - 1
        clocks += c
    out = {"campos": n, "ms_media": sum(pairs) / len(pairs), "p50": percentile(pairs, 50), "p95": percentile(pairs, 95), "p99": percentile(pairs, 99),
           "max": max(pairs), "sobre_20ms_%": 100 * sum(x > 20 for x in pairs) / len(pairs)}
    out.update({name: parts[i] / n for i, name in enumerate(COLUMNS)})
    if clocks:
        out["gpu_mhz"], out["gpu_uso_%"], out["gpu_w"] = (sum(x[i] for x in clocks) / len(clocks) for i in range(3))
    return {k: round(v, 2) for k, v in out.items()}


def main():
    p = argparse.ArgumentParser()
    p.add_argument("salida")
    p.add_argument("escenas", nargs="+")
    p.add_argument("--api", default="vulkan,d3d12,d3d11")
    p.add_argument("--hilos", type=int, default=3)
    p.add_argument("--nucleos", default="0")
    p.add_argument("--sin-orden", dest="orden", default="0")
    p.add_argument("--rondas", type=int, default=3)
    p.add_argument("--escala", type=int, default=4)
    p.add_argument("--tarjeta")
    p.add_argument("--exe", default="")
    p.add_argument("--cadencia", default="pal")
    a = p.parse_args()
    scenes = {}
    for text in a.escenas:
        name, rest = text.split("=", 1)
        drive, rest = (rest[:2], rest[2:]) if rest[1:2] == ":" else ("", rest)
        f = rest.split(":")
        scenes[name] = (drive + f[0], int(f[1]), int(f[2]), ":".join(f[3:]) or None)
    exes = {n: str((ROOT / f).resolve()) for n, f in (x.split("=", 1) for x in a.exe.split(",") if x)} or {"": str(ROOT / "build/bin/alchemy_lab.exe")}
    cases = [(s, api, int(c), int(o), e, r) for s in scenes for api in a.api.split(",") for c in a.nucleos.split(",") for o in a.orden.split(",") for e in exes for r in a.cadencia.split(",")]
    got = {c: [] for c in cases}
    for ronda in range(a.rondas + 1):  # alternadas: una deriva de la maquina afecta a todos los casos
        for c in cases if ronda % 2 else cases[::-1]:
            r = run(a, scenes[c[0]], *c[1:4], exes[c[4]], c[5])
            if ronda:
                got[c].append(r)
        print("ronda", ronda, time.strftime("%H:%M:%S"), flush=True)
    out = {}
    for (scene, api, cores, unordered, exe, rate), rounds in got.items():
        key = f"{scene}.{api}" + (f".{cores}nucleos" if cores else "") + (".sin_orden" if unordered else "") + (f".{exe}" if exe else "") + (f".{rate}" if rate != "pal" else "")
        out[key] = r = summary(rounds)
        print(f"{key:36}", " ".join(f"{k}={r[k]}" for k in ("p50", "p95", "p99", "max", "sobre_20ms_%", "vu1", "gs_cpu", "gpu", "gpu_mhz") if k in r))
    Path(a.salida).write_text(json.dumps(out, indent=1, ensure_ascii=False), encoding="utf-8")


if __name__ == "__main__":
    sys.exit(main())
