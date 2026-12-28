# SPDX-License-Identifier: Apache-2.0
# Copyright (c) 2026 DQ8 Native Recomp contributors
"""El generador de ZING de punta a punta con el disco del usuario y una cinematica de seis segundos.

  python tests/integracion_zing.py [SALIDA.json]     alrededor de un minuto; usa build/zing_prueba y lo borra al acabar
"""
import ctypes
import json
import re
import shutil
import signal
import struct
import subprocess
import sys
import time
from pathlib import Path

RAIZ = Path(__file__).resolve().parents[1]
EXE = RAIZ / "build/bin/alchemy_zing.exe"
BASE = RAIZ / "build/zing_prueba"
VIDEO, CARPETA = "E904/904_A1_W", "E904-904_A1_W"
casos = []


def anota(nombre, bien, detalle=""):
    casos.append({"caso": nombre, "bien": bool(bien), "detalle": str(detalle)})
    print("bien " if bien else "MAL  ", nombre, detalle, flush=True)


def zing(*a, dir="a"):
    r = subprocess.run([EXE, *map(str, a), "--dir", BASE / dir], cwd=RAIZ, capture_output=True, text=True, encoding="utf8")
    return r.returncode, r.stdout + r.stderr


def bloques(dir, tipo="720p"):
    return {p.name: p.read_bytes() for p in sorted((BASE / dir / tipo / CARPETA).glob("*.mp4"))}


class Partida:
    """Lo que cuenta el juego por memoria compartida (src/zing/playing.hpp), sin el juego."""
    def __init__(self):
        k = self.k = ctypes.WinDLL("kernel32")
        for f in (k.CreateMutexW, k.CreateFileMappingW, k.MapViewOfFile):
            f.restype = ctypes.c_void_p
        k.CloseHandle.argtypes = [ctypes.c_void_p]
        k.MapViewOfFile.argtypes = [ctypes.c_void_p, ctypes.c_uint32, ctypes.c_uint32, ctypes.c_uint32, ctypes.c_size_t]
        k.CreateFileMappingW.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_uint32, ctypes.c_uint32, ctypes.c_uint32, ctypes.c_wchar_p]
        self.m = k.CreateMutexW(None, False, "Local\\DQ8NativeRecomp.Jugando")
        self.f = k.CreateFileMappingW(ctypes.c_void_p(-1), None, 4, 0, 64, "Local\\DQ8NativeRecomp.Estado")
        self.v, self.n = k.MapViewOfFile(self.f, 2, 0, 0, 64), 0

    def campo(self, ancho, ultima):
        self.n += 1
        # QueryPerformanceCounter, el mismo reloj que usa el generador.
        ctypes.memmove(self.v + 8, struct.pack("<QIIff??24s", time.perf_counter_ns(), self.n, 0, 15.0, 1.0, False, ancho, ultima.encode()), 50)
        ctypes.memmove(self.v, struct.pack("<I", self.n * 2), 4)

    def cierra(self):
        for h in (self.f, self.m):
            self.k.CloseHandle(h)


def hechas(dir):
    return {p.parent.name for p in (BASE / dir).glob("720p/*/indice.txt")}


def acompanar(dir, pasos, *extra):
    """pasos: (16:9, ultima vista, cinematica que tiene que aparecer). Devuelve lo que hay tras cada uno."""
    j, visto = Partida(), []
    j.campo(pasos[0][0], pasos[0][1])
    p = subprocess.Popen([EXE, "generar", "--acompanar", "--con-bateria", "--calidad", "720", "--perfil", "turbo", *extra, "--dir", BASE / dir], cwd=RAIZ, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    for ancho, ultima, espera in pasos:
        limite = time.time() + 70  # acompanando va despacio a proposito, y el cambio se aplica al acabar el bloque
        while time.time() < limite and espera not in hechas(dir) and p.poll() is None:
            j.campo(ancho, ultima)
            time.sleep(0.02)
        visto.append(hechas(dir))
    j.cierra()
    try:
        return visto, p.wait(20) is not None
    except subprocess.TimeoutExpired:
        p.kill()
        return visto, False


def variantes():
    """4:3 y 16:9 son videos distintos: ni se mezclan ni se sustituyen."""
    normal, ancha = "E904-904_A1", "E904-904_A1_W"
    cod, _ = zing("generar", "--solo", f"E904/904_A1,{VIDEO}", "--calidad", 720, "--perfil", "turbo", "--maximo", 50, dir="v")
    leer = lambda d, c: (BASE / d / "720p" / c / "indice.txt").read_text(encoding="utf8")
    campo = lambda t, k: re.search(rf"^{k} (.*)$", t, re.M)[1]
    n, w = leer("v", normal), leer("v", ancha)
    anota("4:3 y 16:9, cada una con su tamano y su origen", cod == 0 and campo(n, "tamano") == "960 720" and campo(w, "tamano") == "1280 720" and campo(n, "origen") != campo(w, "origen"), f"{campo(n, 'tamano')} y {campo(w, 'tamano')}")
    zing("exportar", BASE / "dos.zing", dir="v")
    cod, t = zing("importar", BASE / "dos.zing", dir="v2")
    iguales = all((BASE / d1 / "720p" / c / "000000.mp4").read_bytes() == (BASE / "v" / "720p" / c / "000000.mp4").read_bytes() for d1 in ("v2",) for c in (normal, ancha))
    anota("un paquete lleva las dos sin mezclarlas", cod == 0 and "bloques=2 " in t and hechas("v2") == {normal, ancha} and iguales, t.strip().splitlines()[-1])
    shutil.rmtree(BASE / "v" / "720p" / ancha)
    zing("exportar", BASE / "solo43.zing", dir="v")
    zing("importar", BASE / "solo43.zing", dir="v3")
    cod, t = zing("generar", "--solo", VIDEO, "--calidad", 720, "--perfil", "turbo", "--maximo", 50, dir="v3")
    anota("tener la 4:3 no da por hecha la 16:9", "hechas=50" in t and "ya_estaban=0" in t and hechas("v3") == {normal, ancha})
    shutil.copytree(BASE / "v" / "720p" / normal, BASE / "v" / "720p" / ancha)
    cod, t = zing("generar", "--solo", VIDEO, "--calidad", 720, "--perfil", "turbo", "--maximo", 50, dir="v")
    anota("una 4:3 puesta en la carpeta de la 16:9 no se acepta", "ya_estaban=0" in t and "hechas=50" in t and campo(leer("v", ancha), "tamano") == "1280 720", t.strip().splitlines()[-1][:110])
    shutil.copy(BASE / "a/catalogo.txt", BASE / "catalogo.txt")
    for d in ("w", "x"):
        (BASE / d).mkdir()
        shutil.copy(BASE / "catalogo.txt", BASE / d / "catalogo.txt")
    visto, cierra = acompanar("w", [(False, "", "L5_CI_B"), (True, "", "L5_CI_W")], "--aspecto", "juego")
    anota("Adaptive Cache sigue el formato de la partida", cierra and visto == [{"L5_CI_B"}, {"L5_CI_B", "L5_CI_W"}], visto)
    visto, cierra = acompanar("w", [(True, "P01", "A06_2_W")], "--aspecto", "juego")
    anota("recuerda el formato, y ver una 4:3 adelanta la cola 16:9", cierra and visto == [{"L5_CI_B", "L5_CI_W", "A06_2_W"}], visto)


def main():
    shutil.rmtree(BASE, ignore_errors=True)
    comun = ["--solo", VIDEO, "--calidad", 720, "--perfil", "turbo"]
    # Entero de una vez, y cortado y reanudado: debe salir lo mismo.
    cod, t = zing("generar", *comun)
    entero = bloques("a")
    anota("genera la cinematica entera", cod == 0 and len(entero) == 3 and "completo" in t, t.strip().splitlines()[-1][:150])
    p = subprocess.Popen([EXE, "generar", *map(str, comun[:-1]), "eco", "--dir", BASE / "b"], cwd=RAIZ, stdout=subprocess.PIPE, text=True, encoding="utf8", creationflags=subprocess.CREATE_NEW_PROCESS_GROUP)
    limite = time.time() + 40
    while time.time() < limite and p.poll() is None and not bloques("b"):
        time.sleep(0.02)
    time.sleep(0.7)  # ya dentro del segundo bloque
    p.send_signal(signal.CTRL_BREAK_EVENT)
    p.wait(20)
    parcial = bloques("b")
    def hechas_en(dir):
        t = (BASE / dir / "720p" / CARPETA / "indice.txt").read_text(encoding="utf8")
        return [(int(a), int(b)) for a, b in re.findall(r"^bloque (\d+) (\d+)", t, re.M)]
    antes = sum(n for _, n in hechas_en("b"))
    anota("se corta a medias y conserva lo hecho", p.returncode == 3 and 0 < antes < 150, f"salida {p.returncode}, {antes} imagenes")
    cod, t = zing("generar", *comun, dir="b")
    hechas = int(re.search(r"hechas=(\d+)", t).group(1))
    anota("reanuda sin repetir", cod == 0 and hechas == 150 - antes and all(bloques('b')[k] == v for k, v in parcial.items()), f"hechas {hechas}")
    fin = 0
    for a, n in hechas_en("b"):
        fin = a + n if a == fin else -1
    anota("tras reanudar, sin huecos ni solapes", fin == 150, hechas_en("b"))
    shutil.rmtree(BASE / "b")
    zing("generar", *comun, "--maximo", 50, dir="b")
    zing("generar", *comun, dir="b")
    anota("en dos veces, los mismos bytes que de una", bloques("b") == entero)
    cod, t = zing("generar", *comun)
    anota("lo ya hecho no se rehace", cod == 0 and "hechas=0" in t)
    # Danos.
    victima = BASE / "b/720p" / CARPETA / "000050.mp4"
    d = bytearray(victima.read_bytes())
    d[len(d) // 2] ^= 1
    victima.write_bytes(d)
    cod, t = zing("verificar", dir="b")
    anota("detecta un bit cambiado", cod == 1 and "bloque 50" in t, t.strip().splitlines()[-1])
    zing("verificar", "--reparar", dir="b")
    cod, t = zing("generar", *comun, dir="b")
    anota("repara solo el bloque danado", "bloques=1 " in t and bloques("b") == entero)
    # Paquetes: parcial, completo, repetido, roto.
    cod, t = zing("generar", *comun, "--maximo", 50, dir="c")
    zing("exportar", BASE / "parcial.zing", dir="c")
    cod, t = zing("exportar", BASE / "todo.zing")
    anota("exporta", cod == 0 and "bloques=3" in t, t.strip().splitlines()[-1])
    cod, t = zing("importar", BASE / "parcial.zing", dir="d")
    anota("importa un paquete parcial", cod == 0 and "bloques=1 ya_estaban=0" in t)
    cod, t = zing("importar", BASE / "todo.zing", dir="d")
    anota("importa solo lo que falta", cod == 0 and "bloques=2 ya_estaban=1" in t and bloques("d") == entero, t.strip().splitlines()[-1])
    roto = bytearray((BASE / "todo.zing").read_bytes())
    roto[-1000] ^= 1
    (BASE / "roto.zing").write_bytes(roto)
    cod, t = zing("importar", BASE / "roto.zing", dir="e")
    anota("descarta el bloque roto de un paquete", cod == 1 and "descartados=1" in t and len(bloques("e")) == 2, t.strip().splitlines()[-1])
    roto[40] ^= 1
    (BASE / "roto.zing").write_bytes(roto)
    cod, t = zing("importar", BASE / "roto.zing", dir="f")
    anota("rechaza un manifiesto alterado", cod == 1 and "ERROR" in t and not (BASE / "f/720p").exists(), t.strip().splitlines()[-1])
    (BASE / "roto.zing").write_bytes((BASE / "todo.zing").read_bytes()[:-5000])
    cod, t = zing("importar", BASE / "roto.zing", dir="g")
    anota("un paquete cortado no deja nada a medias", cod == 1 and not list((BASE / "g").rglob("*.tmp")), t.strip().splitlines()[-1])
    # Cadencia de 60.
    cod, t = zing("generar", "--solo", VIDEO, "--calidad", 720, "--fps", 60, "--perfil", "turbo", "--maximo", 120)
    indice = (BASE / "a/720p60" / CARPETA / "indice.txt").read_text(encoding="utf8")
    anota("a 60, la misma duracion: 150 son 360", cod == 0 and "imagenes 360" in indice and "cadencia 60" in indice)
    variantes()
    # Espacio.
    cod, t = zing("estado", "--solo", VIDEO, "--calidad", 720)
    anota("estima lo que falta", cod == 0 and "faltan 0" in t)
    mal = [c for c in casos if not c["bien"]]
    print(f"{len(casos) - len(mal)} de {len(casos)}")
    if len(sys.argv) > 1:
        Path(sys.argv[1]).write_text(json.dumps(casos, indent=1, ensure_ascii=False) + "\n", encoding="utf8")
    if not mal:
        shutil.rmtree(BASE, ignore_errors=True)
    return len(mal)


sys.exit(main())
