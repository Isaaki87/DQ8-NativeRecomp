# SPDX-License-Identifier: Apache-2.0
# Copyright (c) 2026 DQ8 Native Recomp contributors
"""Intérprete contra código nativo con el juego real: la máquina entera, parte por parte, debe ser la misma.
Necesita la compilación con código nativo, el ELF extraído y la ISO; no entra en ctest.
Uso: python tests/diferencial_f3.py CARPETA_VACIA TARJETA_CON_PARTIDA [arranque|nueva|cargar|acento|disco|identidad|inyeccion]..."""
import concurrent.futures as cf
import re
import shutil
import subprocess
import sys
import time
from pathlib import Path

RAIZ = Path(__file__).resolve().parents[1]
EXE = RAIZ / "build/bin/DQ8 Native Recomp.exe"
MOTORES = {"int": ["--cpu", "interprete"], **{i: ["--cpu", "nativo", "--simd", i] for i in ("sse2", "sse41", "avx2")}}
dir_ = Path(sys.argv[1]).resolve()
tarjeta = Path(sys.argv[2]).resolve()
ESCENAS = {  # opciones, tarjeta, cada cuántos VBlank
    "arranque": (["--parar", 850], False, 1),
    "nueva": (["--inicio", "nueva", "--heroe", "Alche", "--parar", 2600], False, 20),
    "cargar": (["--inicio", "cargar", "--diario", 1, "--parar", 1850], True, 10),
}


def jugar(perfil, con_tarjeta, *args):
    p = dir_ / perfil
    p.mkdir(parents=True, exist_ok=True)
    if con_tarjeta and not (p / "tarjeta.ps2").exists():
        shutil.copy(tarjeta, p / "tarjeta.ps2")
    t = time.time()
    r = subprocess.run([str(EXE), "jugar", "--elf", str(RAIZ / "generated/SLES_539.74.elf"), "--iso", str(RAIZ / "ISO/DQVIII.iso"),
                        "--perfiles", str(dir_), "--perfil", perfil, "--reloj", "1166400000", *map(str, args)],
                       capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=900)
    m = re.search(r'resultado=(\w+) vblank=(\d+) huella=(\w*) error="(.*)"', r.stdout)
    print(f"  [{time.time()-t:4.0f} s] {perfil}: {m.group(0) if m else r.stderr[-400:]}", flush=True)
    return m, r


def escena(nombre):
    args, con, cada = ESCENAS[nombre]
    with cf.ThreadPoolExecutor(4) as e:
        rs = list(e.map(lambda m: jugar(f"{nombre}_{m}", con, *MOTORES[m], *args, "--huellas", f"{cada}:{dir_ / f'{nombre}_{m}.txt'}",
                                        "--sin-traducir", dir_ / f"{nombre}_{m}.faltan"), MOTORES))
    c = subprocess.run([sys.executable, str(RAIZ / "tools/nativo/comparar.py"), *[str(dir_ / f"{nombre}_{m}.txt") for m in MOTORES]], capture_output=True, text=True)
    print(c.stdout, c.stderr, end="")
    # El arranque original no crea tarjeta: entonces no debe haberla en ninguno.
    tarjetas = {f.read_bytes() if f.exists() else None for f in (dir_ / f"{nombre}_{m}" / "tarjeta.ps2" for m in MOTORES)}
    return c.returncode == 0 and all(m and m[1] == "ok" for m, _ in rs) and len({m[3] for m, _ in rs}) == 1 and len(tarjetas) == 1


def acento():
    # Una carpeta con letras fuera de ASCII montaba una tarjeta en blanco y lo guardado se perdía sin avisar.
    m, r = jugar("José", True, "--parar", 60)
    return bool(m) and m[1] == "ok" and not re.search(r"new, unformatted", r.stderr)


def disco():
    # Si la tarjeta no se puede escribir, la sesión no puede acabar en silencio: lo que guardó el juego no está en el disco.
    p = dir_ / "disco"
    (p / "tarjeta.ps2.part").mkdir(parents=True, exist_ok=True)
    m, _ = jugar("disco", True, "--inicio", "nueva", "--heroe", "Ana", "--parar", 2600, "--parar-tras-menus")
    return bool(m) and m[1] == "error" and "tarjeta" in m[4] and (p / "tarjeta.ps2").read_bytes() == tarjeta.read_bytes()


def identidad():
    # Un estado de un motor no se carga en el otro.
    a, _ = jugar("identidad", False, *MOTORES["avx2"], "--guardar-estado", "50:1", "--parar", 60)
    b, _ = jugar("identidad", False, *MOTORES["int"], "--reanudar", 1, "--parar", 60)
    c, _ = jugar("identidad", False, *MOTORES["sse2"], "--reanudar", 1, "--parar", 60)
    return a[1] == "ok" and bool(b) and b[1] == "error" and c[1] == "ok" and c[3] == a[3]


def inyeccion():
    # Control negativo: el comparador debe ver un solo valor cambiado.
    a, b = dir_ / "iny_a.txt", dir_ / "iny_b.txt"
    a.write_text("10 ciclo=1 ee=aa gs=bb\n20 ciclo=2 ee=aa gs=bb\n")
    b.write_text("10 ciclo=1 ee=aa gs=bb\n20 ciclo=2 ee=aa gs=bc\n")
    r = subprocess.run([sys.executable, str(RAIZ / "tools/nativo/comparar.py"), str(a), str(b)], capture_output=True, text=True)
    return r.returncode == 1 and "VBlank 20" in r.stdout and "gs" in r.stdout


if __name__ == "__main__":
    dir_.mkdir(parents=True, exist_ok=True)
    mal = []
    for que in sys.argv[3:] or ["inyeccion", "acento", "disco", "identidad", *ESCENAS]:
        ok = escena(que) if que in ESCENAS else globals()[que]()
        print(("ok     " if ok else "FALLO  ") + que, flush=True)
        mal += [] if ok else [que]
    sys.exit(bool(mal))
