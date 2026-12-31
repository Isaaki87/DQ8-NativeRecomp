#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Integracion con el juego real: cambiar los graficos en marcha solo cambia la imagen.

    python tests/integracion_graficos.py     (necesita ISO/, generated/ y build/bin/DQ8 Native Recomp.exe)

La misma sesion, con el mismo mando, de un tiron y pasando por las tres API, x1 y x2 y los dos modos. Partida y sonido tienen que ser iguales, y al
volver a los graficos del principio, las imagenes tambien. Los perfiles son temporales; ninguna partida del usuario se toca."""
import hashlib
import shutil
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
from integracion_f4 import EXE, caso, casos, huellas, jugar  # noqa: E402
from integracion_f5 import CAMPO, oir  # noqa: E402
from integracion_modos import RESTOS  # noqa: E402

CAMBIOS = ("d3d11:2:original", "vulkan:1:pc", "d3d12:2:pc", "vulkan:2:original", "d3d11:1:pc", "d3d12:1:original")
PASO, COLA = 200, 500


def main():
    base = Path(tempfile.mkdtemp(prefix="alchemy_graficos_"))
    try:
        r = jugar(base / "a", "--gs", "hardware", "--inicio", "nueva", "--heroe", "Ocho", "--grabar-mando", base / "a.pad", "--parar-tras-menus")
        lineas = (base / "a.pad").read_text().split("\n")[:-1]
        empieza = int(lineas[-1].split()[0]) + 200
        fin = empieza + PASO * (len(CAMBIOS) + 1) + COLA
        for v in range(empieza, fin, 100):
            lineas += [f"{v} 16384", f"{v + 8} 0"]
        (base / "b.pad").write_text("\n".join(lineas) + "\n", newline="\n")

        def sesion(nombre, *extra):
            (base / nombre / "principal").mkdir(parents=True)
            subprocess.run([str(EXE), "tarjeta", "crear", str(base / nombre / "principal/tarjeta.ps2")], check=True, capture_output=True)
            return jugar(base / nombre, "--gs", "hardware", "--api", "d3d12", "--repetir-mando", base / "b.pad", "--huellas", f"50:{base / nombre}.h", "--grabar-audio", base / f"{nombre}.wav",
                         "--fotogramas", f"50:{base / nombre}.f", "--parar", fin, *extra)
        cambios = [x for i, c in enumerate(CAMBIOS) for x in ("--cambiar-graficos", f"{empieza + PASO * (i + 1)}:{c}")]
        with ThreadPoolExecutor(2) as hilos:
            o, c = hilos.map(lambda x: sesion(*x), (("o",), ("c", *cambios)))
        ultimo = empieza + PASO * len(CAMBIOS)
        caso("las dos sesiones acaban", r["rc"] == 0 and o["rc"] == 0 and c["rc"] == 0, f"{o['s']} s y {c['s']} s")
        hechos = c["out"].count('graficos "')
        caso("se hacen todos los cambios, y ninguno falla", hechos == len(CAMBIOS) and "no arrancan" not in c["out"], f"{hechos} de {len(CAMBIOS)}")
        h, g = huellas(base / "o.h", RESTOS), huellas(base / "c.h", RESTOS)
        iguales = [v for v in h if h[v] == g.get(v)]
        caso("misma partida", len(h) > 20 and len(iguales) == len(h), f"{len(iguales)} de {len(h)} huellas")
        a, b = oir(base / "o.wav"), oir(base / "c.wav")
        caso("mismo sonido", len(a) >= (fin - 2) * CAMPO and np.array_equal(a, b), f"{len(a)} y {len(b)} muestras")
        fotos = [{f.name: hashlib.sha256(f.read_bytes()).hexdigest() for f in (base / f"{n}.f").iterdir() if int(f.stem) > ultimo + 2} for n in ("o", "c")]
        # La primera imagen de unos graficos recien creados puede diferir: aun no ha compuesto ninguna antes. De la segunda en adelante, ninguna.
        distintas = [k for k in sorted(fotos[0]) if fotos[1].get(k) != fotos[0][k]]
        caso("al volver a los de antes, las mismas imagenes desde la segunda", len(fotos[0]) > 5 and not set(distintas) - {min(fotos[0])}, f"{len(fotos[0]) - len(distintas)} de {len(fotos[0])}")
    finally:
        shutil.rmtree(base, ignore_errors=True)
    malos = sum(not c["ok"] for c in casos)
    print(f"{len(casos) - malos} de {len(casos)}")
    return 1 if malos else 0


if __name__ == "__main__":
    sys.exit(main())
