#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Integracion de F7.1 con el juego real: el Modo PC solo cambia cuantas imagenes se ven.

    python tests/integracion_modos.py [SALIDA.json]     (necesita ISO/, generated/ y build/bin/DQ8 Native Recomp.exe)

Partida, sonido y estados de Adventure Save tienen que ser los del Modo original, con cada limite, API y escala. Los perfiles son temporales;
ninguna partida del usuario se toca."""
import hashlib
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
from integracion_f4 import EXE, caso, casos, huellas, jugar  # noqa: E402
from integracion_f5 import CAMPO, cola, oir  # noqa: E402

GUARDA, FIN = 6200, 6500
DIBUJO = ("gs", "gif", "vif")  # lo que se dibuja y las colas entre hilos
# Tras jugar en Modo PC, el bufer de salida del VU1 puede guardar vertices de una imagen intermedia: restos que el juego no lee (docs/CADENCIA_60.md).
RESTOS = DIBUJO + ("vu",)


def modo(r):
    m = re.search(r"modo=pc limite=(\d+) imagenes=(\d+) presentadas=(\d+) renunciadas=(\d+) tarde=(\d+)", r["out"])
    return tuple(map(int, m.groups())) if m else (0,) * 5


def main():
    base = Path(tempfile.mkdtemp(prefix="alchemy_modos_"))
    try:
        r = jugar(base / "a", "--gs", "hardware", "--inicio", "nueva", "--heroe", "Ocho", "--grabar-mando", base / "a.pad", "--parar-tras-menus")
        lineas = (base / "a.pad").read_text().split("\n")[:-1]
        for v in range(int(lineas[-1].split()[0]) + 200, FIN, 100):
            lineas += [f"{v} 16384", f"{v + 8} 0"]
        (base / "b.pad").write_text("\n".join(lineas) + "\n", newline="\n")

        def seguida(nombre, *extra):
            (base / nombre / "principal").mkdir(parents=True)
            subprocess.run([str(EXE), "tarjeta", "crear", str(base / nombre / "principal/tarjeta.ps2")], check=True, capture_output=True)
            return jugar(base / nombre, "--gs", "hardware", "--api", "d3d12", "--repetir-mando", base / "b.pad", "--huellas", f"50:{base / nombre}.h", "--grabar-audio", base / f"{nombre}.wav",
                         "--guardar-estado", f"{GUARDA}:1", "--guardar-estado", f"{GUARDA + 101}:2", "--parar", FIN, *extra)
        with ThreadPoolExecutor(2) as hilos:
            o, p = hilos.map(lambda x: seguida(*x), (("o",), ("p", "--modo", "pc", "--fps", "60")))
        ref, seguido, sin_restos = oir(base / "o.wav"), huellas(base / "o.h", DIBUJO), huellas(base / "o.h", RESTOS)
        caso("sesion original", r["rc"] == 0 and o["rc"] == 0 and len(ref) >= (FIN - 2) * CAMPO and "modo=pc" not in o["out"], f"{o['s']} s")
        con, sin = huellas(base / "p.h", DIBUJO), huellas(base / "p.h", RESTOS)
        igual, restos = [v for v in seguido if sin_restos[v] == sin.get(v)], sum(seguido[v] != con.get(v) for v in seguido)
        caso("sesion desde el arranque en Modo PC: misma partida y mismo sonido", p["rc"] == 0 and len(igual) == len(seguido) and np.array_equal(ref, oir(base / "p.wav")) and modo(p)[1] > 0, f"{len(igual)} de {len(seguido)} puntos, {modo(p)[1]} imagenes, {restos} puntos con restos en el VU1")

        todo = seguido

        def continua(nombre, origen, ranura, *extra, comparar=True):
            """Sigue el estado `ranura` de la sesion `origen` hasta el final"""
            shutil.copytree(base / origen, base / nombre)
            return jugar(base / nombre, "--repetir-mando", base / "b.pad", "--reanudar", ranura, *(("--huellas", f"50:{base / nombre}.h", "--grabar-audio", base / f"{nombre}.wav") if comparar else ()), "--parar", FIN, *extra)

        def bien(nombre, r, desde=GUARDA, restos=False):
            v, s, seguido = huellas(base / f"{nombre}.h", RESTOS if restos else DIBUJO), oir(base / f"{nombre}.wav"), sin_restos if restos else todo
            puntos = [k for k in seguido if k > desde]
            n = (FIN - desde - 2) * CAMPO
            return r["rc"] == 0 and puntos and all(v.get(k) == seguido[k] for k in puntos) and len(s) >= n and np.array_equal(s[-n:], ref[-n:])

        # 1. Cada limite, API y escala, sin ventana.
        casi = [("30", "d3d12", "1"), ("40", "d3d12", "1"), ("50", "d3d12", "1"), ("60", "d3d12", "2"), ("60", "vulkan", "1"), ("60", "vulkan", "2"), ("60", "d3d11", "1"), ("60", "d3d11", "2")]

        def variante(x):
            nombre = "_".join(x)
            return x, nombre, continua(nombre, "o", "1", "--gs", "hardware", "--modo", "pc", "--fps", x[0], "--api", x[1], "--escala", x[2])
        with ThreadPoolExecutor(4) as hilos:
            for x, nombre, r in hilos.map(variante, casi):
                # La cuenta exacta: tantas imagenes como tocan a ese limite, mas o menos las que quedan en camino.
                tocan = (FIN - GUARDA) * int(x[0]) // 50
                caso(f"Modo PC a {x[0]}, {x[1]} x{x[2]}: misma partida y mismo sonido", bien(nombre, r) and abs(modo(r)[1] - tocan) <= 8, f"{modo(r)[1]} imagenes de {tocan}")

        # 2. Un estado guardado en un modo sirve en el otro, y la imagen que sigue es la misma.
        def cruce(x):
            nombre, origen, extra = x
            return x, continua(nombre, origen, "2", "--gs", "hardware", "--api", "d3d12", "--fotogramas", f"50:{base / nombre}.f", *extra)
        cruces = (("oo", "o", ()), ("po", "p", ()), ("op", "o", ("--modo", "pc")), ("pp", "p", ("--modo", "pc")))
        with ThreadPoolExecutor(4) as hilos:
            for (nombre, origen, extra), r in hilos.map(cruce, cruces):
                texto = f"guardado en {'original' if origen == 'o' else 'PC'}, reanudado en {'PC' if extra else 'original'}"
                caso(texto, bien(nombre, r, GUARDA + 101, origen == "p"))
        fotos = [{f.name: hashlib.sha256(f.read_bytes()).hexdigest() for f in (base / f"{n}.f").iterdir()} for n in ("oo", "po")]
        caso("la imagen original no depende del modo en que se guardo", fotos[0] and fotos[0] == fotos[1], f"{len(fotos[0])} imagenes")

        # 3. Cargar un estado sin cerrar el juego, en Modo PC: hacia delante y hacia atras en el tiempo del juego.
        r = continua("c", "o", "1", "--gs", "hardware", "--modo", "pc", "--cargar-estado", f"{GUARDA + 40}:2")
        caso("cargar un estado en marcha", r["out"].count("estado-cargado") == 2 and bien("c", r, GUARDA + 101), f"{modo(r)[1]} imagenes")
        r = continua("d", "o", "2", "--gs", "hardware", "--modo", "pc", "--cargar-estado", f"{GUARDA + 160}:1")
        caso("cargar un estado anterior", r["out"].count("estado-cargado") == 2 and bien("d", r), f"{modo(r)[1]} imagenes")

        # 4. Con ventana y sonido, en tiempo real, guardando mientras se juega.
        # Comparar captura la maquina entera cada segundo y para el juego unos 30 ms: el sonido se mide en otra pasada, como lo oye el jugador.
        for fps in ("30", "60"):
            opciones = ("--ventana", "--volumen", "0", "--modo", "pc", "--fps", fps)
            r = continua(f"i{fps}", "o", "1", *opciones)
            caso(f"ventana a {fps}: misma partida y mismo sonido", bien(f"i{fps}", r))
            r = continua(f"v{fps}", "o", "1", *opciones, "--guardar-estado", f"{GUARDA + 60}:rapido", "--guardar-estado", f"{GUARDA + 160}:3", "--suspender-al-salir", comparar=False)
            m, tocan = modo(r), (FIN - GUARDA) * int(fps) // 50
            caso(f"ventana a {fps}: guardar jugando no corta el sonido", r["rc"] == 0 and cola(r)[0] == 0 and r["out"].count("estado-guardado") == 3, f"vacios={cola(r)[0]}")
            caso(f"ventana a {fps}: no pasa del limite", tocan * 0.9 < m[2] <= tocan + 8, f"presentadas {m[2]} de {tocan}, tarde {m[4]}")
        r = jugar(base / "v60", "--gs", "hardware", "--reanudar", "suspension", "--parar", FIN + 20)
        caso("la suspension del Modo PC se reanuda en Modo original", r["rc"] == 0 and "estado-cargado" in r["out"])

        # 5. Un fallo de la GPU termina la sesion tambien en Modo PC, sin colgarse ni guardar.
        os.environ["ALCHEMY_PRUEBA_FALLO_GPU"] = str(GUARDA + 60)
        r = continua("gpu", "o", "1", "--gs", "hardware", "--modo", "pc", "--suspender-al-salir")
        del os.environ["ALCHEMY_PRUEBA_FALLO_GPU"]
        quedan = sorted(f.stem for f in (base / "gpu").rglob("*.alcsave"))
        caso("un fallo de GPU termina la sesion", r["rc"] != 0 and "la GPU ha fallado" in r["out"] and quedan == ["1", "2"], f"estados: {quedan}")
    finally:
        shutil.rmtree(base, ignore_errors=True)
    if len(sys.argv) > 1:
        Path(sys.argv[1]).write_text(json.dumps({"exe": hashlib.sha256(EXE.read_bytes()).hexdigest(), "casos": casos}, indent=1, ensure_ascii=False) + "\n", encoding="utf-8", newline="\n")
    malos = sum(not c["ok"] for c in casos)
    print(f"{len(casos) - malos} de {len(casos)}")
    return 1 if malos else 0


if __name__ == "__main__":
    sys.exit(main())
