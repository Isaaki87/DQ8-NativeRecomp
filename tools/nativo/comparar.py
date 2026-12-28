#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Compara dos ficheros de `alchemy jugar --huellas N:F` y señala el primer punto y las partes de la máquina que difieren.
Uso: python tools/nativo/comparar.py REFERENCIA OTRO...   Sale con 1 si algo difiere o falta."""
import sys


def leer(ruta):
    out = {}
    for linea in open(ruta, encoding="utf-8"):
        vb, *campos = linea.split()
        out[int(vb)] = dict(c.split("=", 1) if "=" in c else (c, "") for c in campos)
    return out


def main():
    ref = leer(sys.argv[1])
    malo = not ref
    for ruta in sys.argv[2:]:
        otro = leer(ruta)
        comunes = sorted(ref.keys() & otro.keys())
        iguales = [v for v in comunes if ref[v] == otro[v]]
        sin = sum("sin-captura" in ref[v] for v in comunes)
        print(f"{ruta}: {len(iguales)} de {len(comunes)} puntos iguales, {sin} sin captura (referencia {len(ref)}, este {len(otro)})")
        malo |= len(iguales) != len(comunes) or ref.keys() != otro.keys() or sin == len(comunes)
        for v in [v for v in comunes if ref[v] != otro[v]][:3]:
            a, b = ref[v], otro[v]
            print(f"  VBlank {v}: ciclo {a.get('ciclo')} / {b.get('ciclo')}; difieren:", *[k for k in a if k != "ciclo" and a[k] != b.get(k)])
    sys.exit(malo)


if __name__ == "__main__":
    main()
