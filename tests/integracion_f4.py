#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Integración de F4 con el juego real: AlchemyGS por hardware, sus API e hilos, y Adventure Save con la GPU activa.

    python tests/integracion_f4.py [SALIDA.json]     (necesita ISO/, generated/ y build/bin/DQ8 Native Recomp.exe)

Los perfiles son temporales; ninguna partida del usuario se toca."""
import hashlib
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
EXE = RAIZ / "build/bin/DQ8 Native Recomp.exe"
GUARDA, FIN = 6200, 6400  # en plena escena 3D de la introducción
casos = []


def caso(nombre, ok, detalle=""):
    casos.append({"caso": nombre, "ok": bool(ok), "detalle": detalle})
    print(("bien  " if ok else "FALLO ") + nombre, detalle, flush=True)


def jugar(perfil, *args, espera=280):
    orden = [str(EXE), "jugar", "--elf", str(RAIZ / "generated/SLES_539.74.elf"), "--iso", str(RAIZ / "ISO/DQVIII.iso"), "--perfiles", str(perfil),
             "--reloj", "1166400000", "--cache-shaders", str(RAIZ / "cache/shaders"), *map(str, args)]
    t = time.time()
    r = subprocess.run(orden, capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=espera)
    m = re.search(r"huella=(\w*)", r.stdout)
    return {"rc": r.returncode, "out": r.stdout, "err": r.stderr, "huella": m[1] if m else "", "s": round(time.time() - t, 1)}


def huellas(f, quitar=()):
    """{vblank: {sección: huella}}"""
    out = {}
    for l in f.read_text().split("\n"):
        p = l.split()
        if p:
            out[int(p[0])] = {k: v for k, v in (x.split("=") for x in p[1:]) if k not in quitar}
    return out


def main():
    base = Path(tempfile.mkdtemp(prefix="alchemy_f4_"))
    try:
        # 1. Partida nueva con el piloto, y las mismas pulsaciones más X periódica para pasar los textos.
        r = jugar(base / "a", "--gs", "hardware", "--inicio", "nueva", "--heroe", "Ocho", "--grabar-mando", base / "a.pad", "--parar-tras-menus")
        caso("piloto con GPU", r["rc"] == 0 and "partida creada" in r["out"], f"{r['s']} s")
        lineas = (base / "a.pad").read_text().split("\n")[:-1]
        ultimo = int(lineas[-1].split()[0])
        for v in range(ultimo + 200, FIN, 100):
            lineas += [f"{v} 16384", f"{v + 8} 0"]
        (base / "b.pad").write_text("\n".join(lineas) + "\n", newline="\n")

        # 2. La misma sesión seguida, con y sin GPU. La lógica no puede depender de quién dibuja.
        def seguida(nombre, fin, *extra):
            # El piloto parte de una tarjeta vacia ya formateada; repetir su mando pide lo mismo.
            (base / nombre / "principal").mkdir(parents=True)
            subprocess.run([str(EXE), "tarjeta", "crear", str(base / nombre / "principal/tarjeta.ps2")], check=True, capture_output=True)
            return jugar(base / nombre, "--repetir-mando", base / "b.pad", "--huellas", f"50:{base / nombre}.h", "--parar", fin, *extra)
        corto = 3000
        with ThreadPoolExecutor(2) as hilo:
            sw = hilo.submit(seguida, "sw", corto)
            g = seguida("g", FIN, "--gs", "hardware", "--api", "vulkan", "--guardar-estado", f"{GUARDA}:1")
            sw = sw.result()
        vu = re.search(r"vu1_traducidas=(\d+) vu1_interpretadas=(\d+)", g["out"])
        caso("el producto ejecuta el VU1 traducido", vu and int(vu[1]) > 0 and int(vu[2]) == 0, vu[0] if vu else "")
        caso("sesion seguida con GPU", g["rc"] == 0 and "estado-guardado" in g["out"], f"{g['s']} s")
        quitar = ("gs", "gif", "vif")  # lo que dibuja, y las colas entre hilos
        a, b = huellas(base / "sw.h", quitar), huellas(base / "g.h", quitar)
        iguales = [v for v in a if a[v] == b.get(v)]
        caso("misma maquina con software y con GPU", sw["rc"] == 0 and len(a) >= corto // 50 - 1 and len(iguales) == len(a), f"{len(iguales)} de {len(a)} puntos hasta {corto}")

        # 3. Reanudar en otro proceso, con cada API y número de hilos, acaba donde la sesión seguida.
        estado = next((base / "g").rglob("*.alcsave"))
        tarjeta = next((base / "g").rglob("tarjeta.ps2"), None)
        seguido = {v: h for v, h in huellas(base / "g.h").items() if v > GUARDA}

        def reanudada(nombre, *extra):
            destino = base / nombre / estado.relative_to(base / "g")
            destino.parent.mkdir(parents=True)
            shutil.copy(estado, destino)
            if tarjeta:
                shutil.copy(tarjeta, base / nombre / tarjeta.relative_to(base / "g"))
            return jugar(base / nombre, "--repetir-mando", base / "b.pad", "--reanudar", "1", "--huellas", f"50:{base / nombre}.h", "--parar", FIN, *extra)
        variantes = {f"{api}, 3 hilos": ("--api", api) for api in ("vulkan", "d3d12", "d3d11")}
        variantes |= {f"vulkan, {n} hilos": ("--api", "vulkan", "--hilos", n) for n in (1, 2)}
        for i, (nombre, extra) in enumerate(variantes.items()):
            r = reanudada(f"r{i}", "--gs", "hardware", *extra)
            q = () if "3 hilos" in nombre else ("gif", "vif")
            v = huellas(base / f"r{i}.h", q) if (base / f"r{i}.h").exists() else {}
            s = {k: {n: x for n, x in h.items() if n not in q} for k, h in seguido.items()}
            distintas = sorted({n for k in s for n in s[k] if s[k][n] != v.get(k, {}).get(n)})
            caso(f"reanudar en 3D: {nombre}", r["rc"] == 0 and s and not distintas, f"{len(s)} puntos, distintas: {distintas or 'ninguna'}, {r['s']} s")

        # 4. Los estados no se mezclan entre motores, y rechazarlos no cambia nada en el disco.
        antes = hashlib.sha256(estado.read_bytes()).hexdigest()
        r = reanudada("no")
        caso("software rechaza un estado hecho con GPU", r["rc"] != 0 and "no se reanuda" in r["out"])
        caso("el estado rechazado sigue intacto", hashlib.sha256(next((base / "no").rglob("*.alcsave")).read_bytes()).hexdigest() == antes)

        # 5. Con ventana, a su ritmo: suspender al salir y volver.
        r = reanudada("v", "--ventana", "--suspender-al-salir")
        campos = FIN - GUARDA
        caso("ventana a 50 campos por segundo y suspension", r["rc"] == 0 and "suspension, " in r["out"] and r["s"] >= campos / 50, f"{campos} campos en {r['s']} s con arranque")
        r2 = jugar(base / "v", "--gs", "hardware", "--reanudar", "suspension", "--parar", FIN + 20)
        caso("reanudar la suspension", r2["rc"] == 0 and "estado-cargado" in r2["out"])

        # 6. Un estado hecho a x2 sirve a x1. La maquina sigue igual salvo el GS, que lleva lo dibujado a otra escala.
        r = reanudada("x2", "--gs", "hardware", "--escala", "2", "--guardar-estado", f"{GUARDA + 60}:2")
        r = jugar(base / "x2", "--repetir-mando", base / "b.pad", "--gs", "hardware", "--reanudar", "2", "--huellas", f"50:{base / 'x1'}.h", "--parar", FIN)
        v = huellas(base / "x1.h", quitar) if (base / "x1.h").exists() else {}
        s = {k: {n: x for n, x in h.items() if n not in quitar} for k, h in seguido.items() if k > GUARDA + 60}
        caso("estado hecho a x2 y reanudado a x1", r["rc"] == 0 and s and all(v.get(k) == s[k] for k in s), f"{len(s)} puntos")

        # 7. Matar el proceso mientras guarda con la GPU: la ranura queda con un estado entero, el anterior o el nuevo, y la tarjeta, igual.
        r = reanudada("m", "--gs", "hardware", "--guardar-estado", f"{GUARDA + 10}:rapido")
        dir_m = base / "m" / estado.parent.relative_to(base / "g")
        previa = {f: hashlib.sha256(f.read_bytes()).hexdigest() for f in (base / "m").rglob("tarjeta.ps2")}
        rotos, vistos, en_medio = 0, set(), 0
        N = 24
        for i in range(N):
            q = subprocess.Popen([str(EXE), "jugar", "--elf", str(RAIZ / "generated/SLES_539.74.elf"), "--iso", str(RAIZ / "ISO/DQVIII.iso"), "--perfiles", str(base / "m"),
                                  "--reloj", "1166400000", "--cache-shaders", str(RAIZ / "cache/shaders"), "--gs", "hardware", "--reanudar", "1",
                                  "--guardar-estado", f"{GUARDA + 11 + i}:rapido", "--parar", str(FIN)], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            marca = (dir_m / "rapido.alcsave").stat().st_mtime_ns
            limite = time.time() + 30  # se mata justo cuando aparece el temporal, con un retraso distinto cada vez
            while time.time() < limite and q.poll() is None:
                nuevos = [f for f in dir_m.iterdir() if f.suffix != ".alcsave"]
                cambio = not (dir_m / "rapido.alcsave").exists() or (dir_m / "rapido.alcsave").stat().st_mtime_ns != marca
                if nuevos or cambio:
                    en_medio += not cambio
                    time.sleep(i % 8 * 0.004)
                    break
            q.kill(), q.wait()
            ver = subprocess.run([str(EXE), "estado", "ver", str(dir_m / "rapido.alcsave")], capture_output=True)
            rotos += ver.returncode != 0
            vistos.add(hashlib.sha256((dir_m / "rapido.alcsave").read_bytes()).hexdigest() if (dir_m / "rapido.alcsave").exists() else "")
        igual = all(hashlib.sha256(f.read_bytes()).hexdigest() == h for f, h in previa.items())
        r = jugar(base / "m", "--gs", "hardware", "--reanudar", "rapido", "--parar", FIN)
        caso("cortes al guardar con la GPU", rotos == 0 and igual and en_medio > 0 and "" not in vistos and r["rc"] == 0,
             f"{N} cortes, {en_medio} con el fichero a medias, {rotos} estados rotos, tarjeta {'intacta' if igual else 'CAMBIADA'}")
    finally:
        shutil.rmtree(base, ignore_errors=True)
    malos = [c for c in casos if not c["ok"]]
    if len(sys.argv) > 1:
        Path(sys.argv[1]).write_text(json.dumps({"exe": hashlib.sha256(EXE.read_bytes()).hexdigest(), "casos": casos}, ensure_ascii=False, indent=1) + "\n", encoding="utf-8", newline="\n")
    print(f"{len(casos) - len(malos)} de {len(casos)}")
    return 1 if malos else 0


if __name__ == "__main__":
    sys.exit(main())
