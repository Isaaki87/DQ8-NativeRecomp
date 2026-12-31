# SPDX-License-Identifier: Apache-2.0
# Copyright (c) 2026 DQ8 Native Recomp contributors
"""Valida el prototipo HLE de la profundidad del sol contra las respuestas auténticas, escena a escena y a la vez.

  python tools/nativo/sombra_profundidad.py [--escala 4] [--api vulkan] [--campos N] [--control-negativo] ESCENA...

La sombra nunca contesta al juego (src/hle/depth_shadow.hpp). Falla si se cree capaz de contestar y no coincide bit a bit.
Con --control-negativo se le hace ignorar los huecos de las texturas, y lo que se exige es que falle.
A escala 8 (x2) la respuesta auténtica cambia respecto a la consola: ahí solo se cuenta cuánto difiere.
"""
import argparse
import json
import re
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

RAIZ = Path(__file__).resolve().parents[2]


def pasada(a, escena, datos):
    fin = min(datos["hasta"], datos["desde"] + a.campos)
    pruebas = RAIZ / "partidas/pruebas"
    orden = [RAIZ / "build/bin/alchemy_lab.exe", "--elf", RAIZ / "generated/SLES_539.74.elf", "--iso", RAIZ / "ISO/DQVIII.iso", "--parar", fin + 1,
             "--estado", pruebas / datos["estado"], "--tarjeta", pruebas / datos["tarjeta"], "--mando", RAIZ / "tools/sagetest/banco" / datos["mando"],
             "--vu1", 1, "--gs", a.api, "--escala", a.escala, "--sombra-profundidad", "-"]
    if a.control_negativo:
        orden += ["--sombra-inyectar", "huecos"]
    r = subprocess.run([str(x) for x in orden], cwd=RAIZ, capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=600)
    linea = next((x for x in r.stdout.splitlines() if x.startswith("sombra ")), None)
    if linea is None:
        return escena, None, (r.stdout + r.stderr)[-400:]
    return escena, {k: float(v) for k, v in re.findall(r"(\w+)=([\d.]+)", linea)}, linea


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--escala", type=int, default=4)
    p.add_argument("--api", default="vulkan")
    p.add_argument("--campos", type=int, default=1600)
    p.add_argument("--control-negativo", action="store_true")
    p.add_argument("escenas", nargs="+")
    a = p.parse_args()
    banco = json.loads((RAIZ / "tools/sagetest/banco/banco.json").read_text(encoding="utf-8"))
    banco = banco.get("escenas", banco)
    malas = lecturas = 0
    roto = False
    with ThreadPoolExecutor(4) as grupo:
        for escena, d, linea in grupo.map(lambda e: pasada(a, e, banco[e]), a.escenas):
            print(escena, linea[7:] if d else "SIN DATOS " + linea, flush=True)
            if d is None:
                roto = True
                continue
            malas, lecturas = malas + d["MALAS"], lecturas + d["lecturas"]
    if roto or not lecturas:
        return 2
    if a.control_negativo:
        return 0 if malas else 1
    return 1 if malas and a.escala == 4 else 0


if __name__ == "__main__":
    sys.stdout.reconfigure(encoding="utf-8")
    sys.exit(main())
