# SPDX-License-Identifier: Apache-2.0
# Copyright (c) 2026 DQ8 Native Recomp contributors
"""Prueba de F2 con el juego real. Necesita build/bin/alchemy, el ELF extraído y la ISO; no entra en ctest.
Trabaja solo en la carpeta que se le da. Uso: python tests/integracion_f2.py CARPETA [base|estados|regresion|copias]...
«base» crea lo que usan las demás, que se pueden lanzar a la vez."""
import concurrent.futures as cf
import re
import shutil
import subprocess
import sys
import time
from pathlib import Path

RAIZ = Path(__file__).resolve().parents[1]
EXE = next(p for p in (RAIZ / "build/bin/DQ8 Native Recomp.exe", RAIZ / "build/bin/alchemy") if p.exists())
RELOJ = "1166400000"
dir_ = Path(sys.argv[1]).resolve()
fallos = []


def jugar(perfil, *args):
    t = time.time()
    r = subprocess.run([str(EXE), "jugar", "--elf", str(RAIZ / "generated/SLES_539.74.elf"), "--iso", str(RAIZ / "ISO/DQVIII.iso"),
                        "--perfiles", str(dir_), "--perfil", perfil, "--reloj", RELOJ, *map(str, args)],
                       capture_output=True, text=True, encoding="utf-8", timeout=590)
    m = re.search(r'resultado=(\w+) vblank=(\d+) huella=(\w*) error="(.*)"', r.stdout)
    assert m, r.stdout + r.stderr[-2000:]
    eventos = re.findall(r'evento vblank=(\d+) (\S+) "(.*)"', r.stdout)
    print(f"  [{time.time()-t:4.0f} s] {perfil} {' '.join(map(str, args))}\n      -> {m[1]} {m[2]} {m[3]} {m[4]} {[e[1:] for e in eventos]}", flush=True)
    return {"ok": m[1] == "ok", "vblank": int(m[2]), "huella": m[3], "error": m[4], "eventos": [e[1] for e in eventos], "codigo": r.returncode}


def tarjeta(*args):
    return subprocess.run([str(EXE), "tarjeta", *map(str, args)], capture_output=True, text=True, encoding="utf-8")


def partidas(perfil):
    r = tarjeta("listar", dir_ / perfil / "tarjeta.ps2")
    assert "ecc_malos=0" in r.stdout, r.stdout + r.stderr
    return dict(re.findall(r"^(\S+) ficheros=.* huella=(\w+)$", r.stdout, re.M))


def comprobar(ok, que):
    print(("ok     " if ok else "FALLO  ") + que, flush=True)
    if not ok:
        fallos.append(que)


def perfil(nombre, copia_de=None):
    p = dir_ / nombre
    if p.exists():
        shutil.rmtree(p)
    p.mkdir(parents=True)
    if copia_de:
        shutil.copy(dir_ / copia_de / "tarjeta.ps2", p)


def en_paralelo(*tareas):
    with cf.ThreadPoolExecutor(len(tareas)) as e:
        return [f.result() for f in [e.submit(*t) for t in tareas]]


def base():
    """Partida nueva; estado A en el título, antes de que exista; intento de volver a A con la partida ya creada."""
    perfil("uno")
    r = jugar("uno", "--inicio", "nueva", "--heroe", "Eva", "--aspecto", "16:9", "--guardar-estado", "900:1", "--cargar-estado", "2050:1",
              "--grabar-mando", dir_ / "mando.txt", "--parar", 2100)
    comprobar(r["ok"] and r["eventos"] == ["estado-guardado", "piloto", "estado-rechazado"], "partida creada; volver a A en la misma sesion se rechaza y el juego sigue")
    comprobar(list(partidas("uno")) == ["BESLES-53974dq8_0"], "la partida creada despues de A sigue en la tarjeta")


def regresion():
    """A -> guardar desde el juego -> restaurar A -> más guardados del juego."""
    perfil("dos", "uno")
    shutil.copytree(dir_ / "uno/estados", dir_ / "dos/estados")
    antes, bytes_antes = partidas("dos"), (dir_ / "dos/tarjeta.ps2").read_bytes()
    r = jugar("dos", "--reanudar", "1", "--parar", 10)
    comprobar(not r["ok"] and "tarjeta" in r["error"] and (dir_ / "dos/tarjeta.ps2").read_bytes() == bytes_antes, "arrancar desde A se rechaza y la tarjeta no cambia ni un byte")
    r = jugar("dos", "--inicio", "nueva", "--heroe", "Luz", "--cargar-estado", "700:1", "--guardar-estado", "720:2", "--parar", 2500, "--parar-tras-menus")
    comprobar(r["ok"] and r["eventos"] == ["estado-rechazado", "estado-guardado", "piloto"], "A se rechaza a mitad de sesion y el juego vuelve a guardar")
    dos = partidas("dos")
    comprobar(set(dos) == {"BESLES-53974dq8_0", "BESLES-53974dq8_1"} and dos["BESLES-53974dq8_0"] == antes["BESLES-53974dq8_0"], "la primera partida es identica tras el guardado nuevo")
    for n in ("1", "2"):
        r = jugar("dos", "--reanudar", n, "--parar", 10)
        comprobar(not r["ok"] and partidas("dos") == dos, f"el estado {n}, anterior al ultimo guardado, tampoco se carga")


def estados():
    """Determinismo: título y vídeo inicial; guardar no altera la ejecución y restaurar en otro proceso la reproduce."""
    for p in ("libre", "guarda", "escena"):
        perfil(p, "uno")
    a, b, c = en_paralelo((jugar, "libre", "--inicio", "titulo", "--parar", 1000), (jugar, "guarda", "--inicio", "titulo", "--guardar-estado", "950:1", "--parar", 1000),
                          (jugar, "escena", "--inicio", "cargar", "--diario", 1, "--aspecto", "16:9", "--guardar-estado", "1750:1", "--parar", 1850))
    comprobar(a["ok"] and b["ok"] and a["huella"] == b["huella"], "guardar un estado no altera la ejecucion")
    comprobar(c["ok"] and c["eventos"] == ["piloto", "estado-guardado"], "partida cargada con el aspecto guardado en ella")
    shutil.rmtree(dir_ / "escena2", ignore_errors=True)
    shutil.copytree(dir_ / "escena", dir_ / "escena2")
    d, e, f = en_paralelo((jugar, "guarda", "--reanudar", "1", "--parar", 1000), (jugar, "escena", "--reanudar", "1", "--parar", 1850, "--suspender-al-salir"),
                          (jugar, "escena2", "--reanudar", "1", "--parar", 1849))
    comprobar(d["ok"] and d["huella"] == b["huella"], "titulo: restaurar en otro proceso da el mismo estado, byte a byte")
    comprobar(e["ok"] and e["huella"] == c["huella"], "video inicial: restaurar en otro proceso da el mismo estado, byte a byte")
    comprobar(f["huella"] != c["huella"], "control: un campo menos da otra huella")
    choca = en_paralelo((jugar, "escena2", "--parar", 60), (jugar, "escena2", "--parar", 60))
    comprobar(sorted(x["ok"] for x in choca) == [False, True] and any("otro proceso" in x["error"] for x in choca), "dos sesiones no comparten perfil")
    g = jugar("escena", "--reanudar", "suspension", "--cargar-estado", "1855:1", "--parar", 1860)
    comprobar(g["ok"] and "estado-cargado" in g["eventos"], "suspension al salir y carga dentro de la sesion")


def copias():
    """Exportar e importar; diferencial con el arranque original."""
    perfil("copia")
    psu, tar = dir_ / "copia/eva.psu", dir_ / "copia/tarjeta.ps2"
    comprobar(tarjeta("exportar", dir_ / "uno/tarjeta.ps2", "BESLES-53974dq8_0", psu).returncode == 0 and tarjeta("crear", tar).returncode == 0
              and tarjeta("importar", tar, psu).returncode == 0 and partidas("copia") == partidas("uno"), "exportar a .psu e importar en otra tarjeta conserva la partida")
    comprobar(tarjeta("importar", tar, psu).returncode == 1 and tarjeta("exportar", tar, "BESLES-53974dq8_0", psu).returncode == 1 and tarjeta("crear", tar).returncode == 1
              and partidas("copia") == partidas("uno"), "importar, exportar o crear encima se rechaza")
    perfil("copia2", "copia")
    perfil("original")
    tarjeta("crear", dir_ / "original/tarjeta.ps2")
    perfil("choque", "uno")
    lee, solo, rep, carga, choque = en_paralelo(
        (jugar, "lee", "--inicio", "titulo", "--parar", 200), (jugar, "libre2", "--inicio", "original", "--parar", 200),
        (jugar, "original", "--inicio", "original", "--repetir-mando", dir_ / "mando.txt", "--parar", 2100),
        (jugar, "copia2", "--inicio", "cargar", "--diario", 1, "--parar", 2500, "--parar-tras-menus"),
        (jugar, "choque", "--inicio", "nueva", "--heroe", "Eva", "--aspecto", "4:3", "--parar", 1500))
    comprobar(lee["huella"] == solo["huella"], "antes de la primera pulsacion, observar no altera el arranque original")
    comprobar(rep["huella"] == HUELLA_UNO() and partidas("original") == partidas("uno"), "arranque original con las mismas pulsaciones: mismo estado y misma partida")
    comprobar(carga["ok"], "el juego carga la partida importada")
    comprobar(not choque["ok"] and "aspecto" in choque["error"] and partidas("choque") == partidas("uno"), "aspecto incompatible con la partida existente: se avisa y no se crea nada")


def HUELLA_UNO():
    return (dir_ / "huella_uno.txt").read_text()


def base_y_huella():
    global jugar
    real, ultimo = jugar, {}

    def anotar(*a):
        ultimo.update(real(*a))
        return dict(ultimo)
    jugar = anotar
    base()
    jugar = real
    (dir_ / "huella_uno.txt").write_text(ultimo["huella"])


dir_.mkdir(parents=True, exist_ok=True)
for nombre in sys.argv[2:] or ["base", "regresion", "estados", "copias"]:
    if nombre == "copias":  # perfiles gemelos: cada proceso necesita su propia tarjeta
        perfil("lee", "uno"), perfil("libre2", "uno")
    {"base": base_y_huella, "regresion": regresion, "estados": estados, "copias": copias}[nombre]()
print(f"{len(fallos)} fallos" if fallos else "todo correcto")
sys.exit(bool(fallos))
