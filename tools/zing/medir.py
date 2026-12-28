# SPDX-License-Identifier: Apache-2.0
# Copyright (c) 2026 DQ8 Native Recomp contributors
"""Consumo, temperatura, VRAM y velocidad de cada perfil de ZING en una GPU de NVIDIA. Solo, sin nada mas abierto.

  python tools/zing/medir.py SALIDA.json [opciones de «generar»]
"""
import json
import re
import shutil
import subprocess
import sys
import threading
import time
from pathlib import Path

RAIZ = Path(__file__).resolve().parents[2]
DIR = RAIZ / "build/zing_medida"


class Vatios(threading.Thread):
    def __init__(self):
        super().__init__(daemon=True)
        self.v = []
        self.p = subprocess.Popen(["nvidia-smi", "--query-gpu=power.draw,temperature.gpu,memory.used,utilization.gpu", "--format=csv,noheader,nounits", "-lms", "100"], stdout=subprocess.PIPE, text=True)
        self.start()

    def run(self):
        for linea in self.p.stdout:
            self.v.append((time.time(), *map(float, linea.split(","))))

    def entre(self, a, b):
        return [x for x in self.v if a <= x[0] <= b]


def media(v, i):
    return sum(x[i] for x in v) / len(v)


def main():
    m = Vatios()
    t = time.time()
    time.sleep(5)
    reposo = m.entre(t + 1, time.time())
    base = media(reposo, 1)
    salida = {"reposo_w": round(base, 1), "reposo_mb": round(media(reposo, 3)), "opciones": sys.argv[2:], "perfiles": {}}
    print(salida, flush=True)
    for perfil in ("turbo", "equilibrado", "eco"):
        shutil.rmtree(DIR, ignore_errors=True)
        t = time.time()
        r = subprocess.run([RAIZ / "build/bin/alchemy_zing.exe", "generar", "--dir", DIR, "--perfil", perfil, *sys.argv[2:]], cwd=RAIZ, capture_output=True, text=True, encoding="utf8")
        v = m.entre(t, time.time())
        hechas = int(re.search(r"hechas=(\d+)", r.stdout).group(1))
        s = v[-1][0] - v[0][0]
        julios = media(v, 1) * s
        d = {"imagenes": hechas, "segundos": round(s, 1), "ips": round(hechas / s, 1), "vatios": round(media(v, 1), 1), "vatios_max": max(x[1] for x in v), "temperatura_max": max(x[2] for x in v),
             "vram_mb": max(x[3] for x in v) - salida["reposo_mb"], "julios_por_imagen": round(julios / hechas, 2), "julios_por_imagen_sin_reposo": round((julios - base * s) / hechas, 2)}
        salida["perfiles"][perfil] = d
        print(perfil, d, flush=True)
        time.sleep(4)
    m.p.kill()
    shutil.rmtree(DIR, ignore_errors=True)
    Path(sys.argv[1]).write_text(json.dumps(salida, indent=1) + "\n", encoding="utf8")


if __name__ == "__main__":
    main()
