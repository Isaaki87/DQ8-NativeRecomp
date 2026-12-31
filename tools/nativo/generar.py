#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Traduce a C++ el ELF y los overlays de la ISO PAL del usuario. Todo queda en generated/, que no se versiona.

    python tools/nativo/generar.py      (necesita build/bin/eerecomp y vurecomp; después, volver a configurar y compilar)
    Opciones, para Alchemy Builder: --iso F, --generado DIR y --bin DIR, la carpeta con los recompiladores
"""
import argparse
import hashlib
import shutil
import subprocess
import sys
from pathlib import Path

RAIZ = Path(__file__).resolve().parents[2]
sys.path[:0] = [str(RAIZ / "tools/trazas"), str(RAIZ / "tools/nativo")]
import extraer_elf  # noqa: E402
import vu1_receta  # noqa: E402


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--iso", type=Path, default=RAIZ / "ISO/DQVIII.iso")
    p.add_argument("--generado", type=Path, default=RAIZ / "generated")
    p.add_argument("--bin", type=Path, default=RAIZ / "build/bin")
    a = p.parse_args()
    GEN = a.generado
    exe = next((p for p in (a.bin / "eerecomp.exe", a.bin / "eerecomp") if p.exists()), None)
    if not exe:
        sys.exit("Falta build/bin/eerecomp: cmake --build build --target eerecomp")
    print("== extraer", flush=True)
    extraer_elf.main(a.iso, GEN)
    if shutil.disk_usage(GEN).free < 2 * 10**9:
        sys.exit("Quedan menos de 2 GB libres")
    print("== traducir", flush=True)
    orden = [str(exe), str(GEN / "SLES_539.74.elf"), "--overlays", str(GEN / "overlays"), "--out", str(GEN / "ee")]
    entradas = RAIZ / "tools/nativo/entradas.txt"  # entradas halladas al jugar que el análisis no ve
    if entradas.exists():
        orden += ["--entries", str(entradas)]
    r = subprocess.run(orden, capture_output=True, text=True)
    print("\n".join(l for l in r.stdout.splitlines() if not l.startswith("rejected")), r.stderr)
    if r.returncode:
        sys.exit(r.returncode)
    identidad(GEN / "ee")
    # Los programas VU1 salen del propio ELF con la receta; los que falten se graban jugando: alchemy jugar --grabar-vu1 generated/vu1_programas
    print("== vu1", flush=True)
    vu1_receta.montar((GEN / "SLES_539.74.elf").read_bytes(), GEN / "vu1_programas", RAIZ / "tools/nativo/vu1_receta.txt")
    if any((GEN / "vu1_programas").glob("*.bin")):
        subprocess.run([str(exe.with_name("vurecomp" + exe.suffix)), str(GEN / "vu1_programas"), str(GEN / "vu1"), str(GEN / "vu1_rapido")], check=True)
        identidad(GEN / "vu1")  # la de referencia; se compila vu1_rapido, que da lo mismo
        identidad(GEN / "vu1_rapido")


def identidad(carpeta):
    h = hashlib.sha256()
    for f in sorted(carpeta.glob("*.?pp")):
        h.update(f.name.encode() + hashlib.sha256(f.read_bytes()).digest())
    (carpeta / "id.txt").write_text(h.hexdigest()[:16])
    print("identidad de", carpeta.name, h.hexdigest()[:16])


if __name__ == "__main__":
    main()
