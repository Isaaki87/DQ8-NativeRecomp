#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""DepthHLE con el juego real: con el atajo o sin el, la misma partida, el mismo sonido y los mismos estados.

    python tests/integracion_depthhle.py [SALIDA.json]     (necesita ISO/, generated/, build/bin/DQ8 Native Recomp.exe y partidas/pruebas/banco)

Se guarda y se carga en mitad de las lecturas, con cada API y a x2. Trabaja con copias de las partidas del banco de pruebas."""
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
from integracion_f4 import RAIZ, caso, casos, huellas, jugar  # noqa: E402
from integracion_f5 import CAMPO, cola, oir  # noqa: E402

BANCO = RAIZ / "tools/sagetest/banco"
ESCENAS = json.loads((BANCO / "banco.json").read_text(encoding="utf-8"))
ESCENAS = ESCENAS.get("escenas", ESCENAS)
RESTOS = ("gs", "gif", "vif", "vu")  # como en integracion_modos.py: lo que se dibuja, las colas y los restos de las intermedias
PC = ("--modo", "pc", "--fps", "60")
HLE = (*PC, "--depthhle", "si")


def cuenta(r):
    m = re.search(r"depthhle lecturas=(\d+) contesta=(\d+) rechaza=(\d+) ensaya=(\d+) dormido=(\d+) despierta=(\d+)", r["out"])
    return dict(zip(("lecturas", "contesta", "rechaza", "ensaya", "dormido", "despierta"), map(int, m.groups()))) if m else {}


def main():
    base = Path(tempfile.mkdtemp(prefix="alchemy_depthhle_"))
    try:
        def corre(x):
            """nombre, escena, campos, opciones"""
            nombre, escena, campos, extra = x
            e, p = ESCENAS[escena], base / nombre / "principal"
            (p / "estados").mkdir(parents=True)
            shutil.copy(RAIZ / "partidas/pruebas" / e["tarjeta"], p / "tarjeta.ps2")
            shutil.copy(RAIZ / "partidas/pruebas" / e["estado"], p / "estados/1.alcsave")
            compara = () if nombre == "ventana" else ("--huellas", f"25:{base / nombre}.h", "--grabar-audio", base / f"{nombre}.wav")
            return jugar(base / nombre, "--repetir-mando", BANCO / e["mando"], "--reanudar", "1", *compara, "--parar", e["desde"] + campos, *extra)

        def igual(nombre, ref, desde=0, fin=0):
            a, b = huellas(base / f"{ref}.h", RESTOS), huellas(base / f"{nombre}.h", RESTOS)
            puntos = [v for v in a if v > desde]
            x, y = oir(base / f"{ref}.wav"), oir(base / f"{nombre}.wav")
            n = (fin - desde - 2) * CAMPO if desde else len(x)
            return len(puntos) > 3 and all(b.get(v) == a[v] for v in puntos) and n > 0 and np.array_equal(x[-n:], y[-n:]), f"{len(puntos)} puntos"

        S, M = ESCENAS["sol"]["desde"], ESCENAS["combate-magia"]["desde"]
        G = "--gs", "hardware", "--api"
        trabajos = [("sol", "sol", 300, (*G, "vulkan")), ("magia", "combate-magia", 400, (*G, "vulkan"))]
        for api in ("vulkan", "d3d12", "d3d11"):
            trabajos += [(f"sol_{api}", "sol", 300, (*G, api, "--escala", "2", *HLE)), (f"magia_{api}", "combate-magia", 400, (*G, api, "--escala", "2", *HLE))]
        # Guardar no cambia nada; y cargar, hacia delante o hacia atras, a mitad de las lecturas.
        trabajos += [("guarda", "sol", 300, (*G, "vulkan", *HLE, "--guardar-estado", f"{S + 101}:2", "--guardar-estado", f"{S + 151}:3")),
                     ("atras", "sol", 300, (*G, "vulkan", *HLE, "--guardar-estado", f"{S + 60}:2", "--cargar-estado", f"{S + 140}:2"))]
        with ThreadPoolExecutor(4) as hilos:
            r = dict(zip((t[0] for t in trabajos), hilos.map(corre, trabajos)))
        for n in ("sol", "magia"):
            caso(f"{n}: referencia, Modo original", r[n]["rc"] == 0 and not cuenta(r[n]), f"{r[n]['s']} s")
            for api in ("vulkan", "d3d12", "d3d11"):
                x, k = r[f"{n}_{api}"], cuenta(r[f"{n}_{api}"])
                ok, d = igual(f"{n}_{api}", n)
                caso(f"{n}, {api} x2: misma partida y mismo sonido", x["rc"] == 0 and ok and k.get("contesta", 0) > 0.8 * k["lecturas"], f"{d}, {k}")
        for n, texto in (("guarda", "guardar dos veces mientras lee"), ("atras", "cargar un estado anterior sin salir")):
            ok, d = igual(n, "sol", S + 150 if n == "atras" else 0, S + 300)
            caso(texto, r[n]["rc"] == 0 and ok and cuenta(r[n])["despierta"] >= 2, f"{d}, {cuenta(r[n])}")

        # Un estado guardado con el atajo se reanuda sin el, y al reves.
        def cruce(x):
            nombre, origen, ranura, extra = x
            shutil.copytree(base / origen, base / nombre)
            return jugar(base / nombre, "--repetir-mando", BANCO / ESCENAS["sol"]["mando"], "--reanudar", ranura, "--huellas", f"25:{base / nombre}.h", "--grabar-audio", base / f"{nombre}.wav", "--parar", S + 300, *extra)
        cruces = [("con_sin", "guarda", "2", (*G, "vulkan")), ("con_pc", "guarda", "3", (*G, "d3d12", *PC)), ("con_con", "guarda", "2", (*G, "vulkan", "--escala", "2", *HLE))]
        with ThreadPoolExecutor(3) as hilos:
            for (nombre, _, ranura, _), x in zip(cruces, hilos.map(cruce, cruces)):
                ok, d = igual(nombre, "sol", S + (101 if ranura == "2" else 151), S + 300)
                caso(f"estado guardado con DepthHLE y reanudado en {dict(con_sin='Modo original', con_pc='Modo PC sin el', con_con='Modo PC con el, a x2')[nombre]}", x["rc"] == 0 and ok, d)

        # Con ventana y sonido, en tiempo real.
        # Sin huellas ni grabacion: capturar la maquina para el juego unos 30 ms cada vez.
        x = corre(("ventana", "sol", 460, ("--ventana", "--volumen", "0", "--api", "vulkan", "--escala", "2", *HLE)))
        caso("ventana, en tiempo real: sin silencios", x["rc"] == 0 and "silencio_ms=0.0" in x["out"] and cuenta(x)["contesta"] > 0, f"vacios={cola(x)[0]}, {cuenta(x)}, {x['s']} s")

        # Si la GPU falla, a mitad de las lecturas o justo al despertar, la sesion termina: nadie se queda esperando.
        for v in (S + 1, S + 120):
            os.environ["ALCHEMY_PRUEBA_FALLO_GPU"] = str(v)
            try:
                x = corre((f"gpu{v}", "sol", 300, (*G, "vulkan", *HLE)))
            except subprocess.TimeoutExpired:
                x = {"rc": 0, "out": "colgado"}
            finally:
                del os.environ["ALCHEMY_PRUEBA_FALLO_GPU"]
            caso(f"un fallo de GPU en el campo {v} termina la sesion", x["rc"] != 0 and "la GPU ha fallado" in x["out"])
    finally:
        shutil.rmtree(base, ignore_errors=True)
    if len(sys.argv) > 1:
        Path(sys.argv[1]).write_text(json.dumps(casos, indent=1, ensure_ascii=False) + "\n", encoding="utf-8", newline="\n")
    malos = sum(not c["ok"] for c in casos)
    print(f"{len(casos) - malos} de {len(casos)}")
    return 1 if malos else 0


if __name__ == "__main__":
    sys.exit(main())
