#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Inventario de overlays MWo3 y de microcódigo VU del ELF PAL. Solo direcciones, tamaños y recuentos: ningún byte del juego.
Uso: python tools/nativo/inventario.py SALIDA.json [ESTADO_BRUTO]   (el estado permite saber qué paquete tiene cargado el VU0)"""
import hashlib
import json
import struct
import sys
from collections import Counter
from pathlib import Path

RAIZ = Path(__file__).resolve().parents[2]
ELF, BASE = (RAIZ / "generated/SLES_539.74.elf").read_bytes(), 0x100000
W = struct.unpack_from("<%dI" % (3015296 // 4), ELF, 0x180)
INDICES = ["TITLE", "CASINO", "VIEWER", "BATTLE", "MENU", "SHOP"]  # orden de la tabla del juego en 0x3A1440
VU_INI, VU_FIN = 0x38DA80, 0x39CD80


def w(a):
    return W[(a - BASE) // 4]


def cadena(a):
    i = a - BASE + 0x180
    return ELF[i:ELF.index(b"\0", i)].decode("ascii")


def overlays():
    out = []
    for i, nombre in enumerate(INDICES):
        ruta = cadena(w(0x3A1440 + 4 * i))
        f = RAIZ / f"generated/overlays/45ec80_{nombre}.bin"
        e = {"indice": i, "ruta": ruta, "en_disco": f.exists()}
        if f.exists():
            d = f.read_bytes()
            m, ident, base, texto, datos, bss, c0, c1 = struct.unpack_from("<8I", d)
            assert m == 0x336F574D and nombre in ruta
            e |= {"id": ident, "base": hex(base), "texto": texto, "datos": datos, "bss": bss, "constructores": (c1 - c0) // 4, "sha256": hashlib.sha256(d).hexdigest()}
        out.append(e)
    return out


def cargas():
    """Llamadas directas al cargador síncrono, con el índice que pasan (addiu a0, zero, N) si es constante."""
    out = []
    for i, x in enumerate(W[:(0x3DD400 - BASE) // 4]):
        if x == 0x0C000000 | 0x168950 >> 2:
            cerca = [W[i + 1]] + [W[i - k] for k in range(1, 4)]
            n = next((y & 0xFFFF for y in cerca if y >> 16 == 0x2404), None)
            out.append({"desde": hex(BASE + 4 * i), "overlay": INDICES[n] if n is not None and n < 6 else "variable"})
    return out


def paquetes():
    out, a = [], VU_INI
    while a < VU_FIN:
        x = w(a)
        if x >> 24 == 0x4A and x & 0xFFFF < 2048:
            n = x >> 16 & 0xFF or 256
            out.append({"en": hex(a), "vu": hex((x & 0xFFFF) * 8), "instrucciones": n})
            a += 4 + n * 8
        else:
            a += 4
    return out


def main():
    pk = paquetes()
    inv = {"overlays": overlays(), "cargas_directas": cargas(),
           "escenas": [{"escena": i, "entrada": hex(w(0x3A13B0 + 4 * i)), "paso": hex(w(0x3A13E0 + 4 * i)), "salida": hex(w(0x3A1410 + 4 * i)),
                        "overlay": {0x16854C: "TITLE", 0x16859C: "VIEWER", 0x168604: "BATTLE"}[w(0x3C2920 + 4 * i)]} for i in range(12)],
           "vu_paquetes": pk, "vu_instrucciones": sum(p["instrucciones"] for p in pk)}
    if len(sys.argv) > 2:
        est = Path(sys.argv[2]).read_bytes()
        inv["vu_en_estado"] = [p["en"] for p in pk if p["instrucciones"] > 8 and
                               ELF[int(p["en"], 16) - BASE + 0x184:][:p["instrucciones"] * 8] in est[(32 << 20) + 4096:]]
    prog = Counter(f.stem.split("_")[1] for f in (RAIZ / "generated/vu1_programas").glob("*.bin"))
    inv["vu1_ejecutados"] = {"programas": sum(prog.values()), "por_entrada": dict(sorted(prog.items()))}
    Path(sys.argv[1]).write_text(json.dumps(inv, indent=1, ensure_ascii=False) + "\n", encoding="utf-8")
    print(len(inv["vu_paquetes"]), "paquetes,", inv["vu_instrucciones"], "instrucciones;", inv["cargas_directas"])
    print(inv["overlays"], inv["escenas"], inv.get("vu_en_estado"), sep="\n")


if __name__ == "__main__":
    main()
