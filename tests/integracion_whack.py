#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""WHACK con el juego real: valores, trucos por el canal del lanzador, guardar en la iglesia y volver a cargar.

    python tests/integracion_whack.py     (necesita ISO/, generated/, build/bin/DQ8 Native Recomp.exe y partidas/pruebas/farebury.ps2)

Trabaja con copias temporales de la tarjeta de pruebas; ninguna partida se toca."""
import json
import re
import shutil
import subprocess
import sys
import tempfile
import time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

RAIZ = Path(__file__).resolve().parents[1]
PRUEBAS = RAIZ / "partidas/pruebas"
X, ABAJO = 16384, 64
fallos = 0


def caso(nombre, ok, detalle=""):
    global fallos
    fallos += not ok
    print(("bien  " if ok else "FALLO ") + nombre, detalle, flush=True)


def jugar(base, *args, ordenes=None):
    """Una sesión sin ventana. `ordenes` se envían por el canal, de una en una, desde que hay partida; devuelve también sus respuestas."""
    orden = [str(RAIZ / "build/bin/DQ8 Native Recomp.exe"), "jugar", "--elf", str(RAIZ / "generated/SLES_539.74.elf"), "--iso", str(RAIZ / "ISO/DQVIII.iso"), "--perfiles", str(base), "--perfil", "p",
             "--reloj", "1166400000", "--gs", "hardware", "--cache-shaders", str(RAIZ / "cache/shaders"), *map(str, args)]
    p = subprocess.Popen(orden, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True, encoding="utf-8", errors="replace")
    respuestas, canal, n = [], base / "p/whack", 0
    pendientes = list(ordenes or [])
    while pendientes and p.poll() is None:
        n += 1
        tmp = canal / "ordenes.tmp"
        if not canal.is_dir():
            time.sleep(0.2)
            continue
        dentro = bool(respuestas)
        tmp.write_text(f"id={n}\n" + (pendientes[0] if dentro else "") + "\n", encoding="utf-8")
        tmp.replace(canal / "ordenes.txt")
        limite = time.time() + 20
        while time.time() < limite and p.poll() is None:
            time.sleep(0.05)
            try:
                e = json.loads((canal / "estado.json").read_text(encoding="utf-8"))
            except (OSError, ValueError):
                continue
            if e["id"] == str(n):
                if dentro:
                    pendientes.pop(0)
                if dentro or e["en_partida"]:
                    respuestas.append(e)
                break
        if not dentro:
            time.sleep(0.5)
    try:
        out = p.communicate(timeout=170)[0]
    except subprocess.TimeoutExpired:
        p.kill()
        raise
    m = re.search(r"huella=(\w+)", out)
    return {"rc": p.returncode, "out": out, "huella": m[1] if m else "", "canal": respuestas}


def main():
    base = Path(tempfile.mkdtemp(prefix="alchemy_whack_"))
    try:
        def perfil(nombre, tarjeta=PRUEBAS / "farebury.ps2"):
            (base / nombre / "p").mkdir(parents=True)
            shutil.copyfile(tarjeta, base / nombre / "p/tarjeta.ps2")
            return base / nombre
        # Las pulsaciones que cargan el diario 2 y, después, confesarse y guardar en el diario 3, que está libre.
        mando = (PRUEBAS / "cargar_farebury.pad").read_text().split("\n")[:-1]
        for t in range(1700, 2700, 60):
            mando += [f"{t} {X}", f"{t + 6} 0"]
        mando += [f"2780 {ABAJO}", "2786 0"]
        for t in range(2840, 3300, 60):
            mando += [f"{t} {X}", f"{t + 6} 0"]
        pad = base / "guardar.pad"
        pad.write_text("\n".join(mando) + "\n", newline="\n")

        # 1. En paralelo: guardar con WHACK, guardar sin él, y el canal sobre la partida limpia.
        a, b, c = perfil("a"), perfil("b"), perfil("c")
        with ThreadPoolExecutor(3) as hilos:
            fa = hilos.submit(jugar, a, "--repetir-mando", pad, "--parar", 3400, "--guardar-estado", "3350:1", "--whack", "oro=54321", "--whack", "fichas=777", "--whack", "habilidad.heroe.1=30", "--whack", "multiplicar-oro=5")
            fb = hilos.submit(jugar, b, "--repetir-mando", pad, "--parar", 3400)
            fc = hilos.submit(jugar, c, "--inicio", "cargar", "--diario", 2, "--parar", 3000, "--whack", "canal",
                              ordenes=["hp-infinito=si\nsin-encuentros=si", "oro=100000000\nnada=1", "hp-infinito=no\nsin-encuentros=no\nfichas=5"])
            ra, rb, rc = fa.result(), fb.result(), fc.result()
        marcas = a / "p/whack/marcas.txt"
        texto = marcas.read_text(encoding="utf-8") if marcas.exists() else ""
        caso("guardar una partida modificada la marca", ra["rc"] == 0 and texto.count("diario ") == 1 and texto.count("estado ") == 1)
        caso("sin WHACK no queda rastro", rb["rc"] == 0 and not (b / "p/whack").exists() and "whack" not in rb["out"])
        e = rc["canal"]
        caso("canal: consulta de la partida limpia", len(e) == 4 and not e[0]["partida_modificada"] and not any(v not in (False, 1) for v in e[0]["trucos"].values()) and len(e[0]["valores"]) == 26, str(e[0]["valores"].get("oro")) if e else "")
        caso("canal: activar", len(e) == 4 and e[1]["trucos"]["hp-infinito"] and e[1]["trucos"]["sin-encuentros"] and not e[1]["errores"])
        caso("canal: lo que no vale se rechaza y no cambia nada", len(e) == 4 and len(e[2]["errores"]) == 2 and e[2]["valores"]["oro"] == e[0]["valores"]["oro"])
        caso("canal: desactivar y cambiar un valor", len(e) == 4 and not e[3]["trucos"]["hp-infinito"] and e[3]["valores"]["fichas"] == 5 and e[3]["partida_modificada"])

        # 2. En paralelo: cargar lo guardado, cargar el diario intacto de la misma tarjeta y reanudar el estado.
        d, r = base / "d", base / "r"
        shutil.copytree(a, d), shutil.copytree(a, r)
        with ThreadPoolExecutor(3) as hilos:
            fa = hilos.submit(jugar, a, "--inicio", "cargar", "--diario", 3, "--parar", 2200, "--whack", "canal", ordenes=[""])
            fd = hilos.submit(jugar, d, "--inicio", "cargar", "--diario", 2, "--parar", 2200, "--whack", "canal", ordenes=[""])
            fr = hilos.submit(jugar, r, "--reanudar", "1", "--parar", 3900, "--whack", "canal", ordenes=[""])
            ra, rd, rr = fa.result(), fd.result(), fr.result()
        e = ra["canal"][-1] if ra["canal"] else {}
        caso("la partida modificada se carga con sus valores y se reconoce", e.get("partida_modificada") and e["valores"]["oro"] == 54321 and e["valores"]["fichas"] == 777 and e["valores"]["habilidad.heroe.1"] == 30 and e["diarios_modificados"] == [3])
        e = rd["canal"][-1] if rd["canal"] else {}
        caso("el diario intacto sigue limpio", e and not e["partida_modificada"] and e["valores"]["oro"] != 54321)
        e = rr["canal"][-1] if rr["canal"] else {}
        caso("el estado modificado se reanuda y se reconoce", "estado-cargado" in rr["out"] and e.get("partida_modificada") and e["valores"]["oro"] == 54321)
        # 3. Con el canal abierto y sin órdenes que cambien nada, la máquina acaba igual que sin WHACK.
        f, g = perfil("f"), perfil("g")
        with ThreadPoolExecutor(2) as hilos:
            ff = hilos.submit(jugar, f, "--inicio", "cargar", "--diario", 2, "--parar", 2200)
            fg = hilos.submit(jugar, g, "--inicio", "cargar", "--diario", 2, "--parar", 2200, "--whack", "canal", "--whack", "hp-infinito=no", ordenes=[""])
            ff, fg = ff.result(), fg.result()
        caso("apagado, la maquina es identica", ff["huella"] and ff["huella"] == fg["huella"], ff["huella"])
    finally:
        shutil.rmtree(base, ignore_errors=True)
    print(f"{fallos} fallos")
    return 1 if fallos else 0


if __name__ == "__main__":
    sys.exit(main())
