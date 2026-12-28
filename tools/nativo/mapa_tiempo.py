#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Quien lee cada reloj del juego PAL y quien usa pasos fijos por imagen. Rehace los datos de docs/MAPA_TEMPORAL.md.

    python tools/nativo/mapa_tiempo.py [SALIDA.json]

Busca en el ELF del usuario y en los overlays ya extraidos (generated/overlays) las llamadas a las funciones de tiempo y las lecturas
relativas a gp de los contadores y constantes. Solo saca direcciones: nada del juego."""
import json
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from desensamblar import LOADS, ROOT, Image  # noqa: E402

GP = 0x3E7270
FUNCTIONS = {"paso_por_imagen_float": 0x167A00, "intervalo_entero": 0x167A50, "intervalo": 0x144360, "fijar_intervalo": 0x144370, "tiempo_medido": 0x144350,
             "constante_pal_1.2": 0x305310, "avanzar_animacion": 0x1FD7E0, "avanzar_contador": 0x1419A0, "azar": 0x132D38}
GLOBALS = {"contador_vblank": 0x3E02B8, "contador_imagenes": 0x3E0290, "constante_1.2_a": 0x3DF42C, "constante_1.2_b": 0x3DF538,
           "paso_a": GP - 0x71D0, "paso_b": GP - 0x71D4, "paso_c": GP - 0x71D8}


def images():
    out = {"ELF": Image(str(ROOT / "generated/SLES_539.74.elf"))}
    for p in sorted((ROOT / "generated/overlays").glob("45ec80_*.bin")):
        out[p.stem.split("_", 1)[1]] = Image(str(p))
    return out


def words(im):
    for base, data in im.segments:
        for k in range(0, len(data) - 3, 4):
            yield base + k, struct.unpack_from("<I", data, k)[0]


def function_of(im, at):
    """Inicio probable: el `addiu sp, sp, -n` anterior mas cercano."""
    for b in range(at, max(0, at - 0x9000), -4):
        w = im.word(b)
        if w is None:
            break
        if w >> 16 == 0x27BD and w & 0x8000:
            return b
    return 0


def main():
    calls = {3 << 26 | a >> 2: n for n, a in FUNCTIONS.items()} | {2 << 26 | a >> 2: n for n, a in FUNCTIONS.items()}
    reads = {(a - GP) & 0xFFFF: n for n, a in GLOBALS.items()}
    out = {n: [] for n in [*FUNCTIONS, *GLOBALS]}
    for name, im in images().items():
        for at, w in words(im):
            hit = calls.get(w)
            if hit is None and w >> 26 in LOADS and w >> 21 & 31 == 28:
                hit = reads.get(w & 0xFFFF)
            if hit:
                writes = LOADS.get(w >> 26, "").startswith("s")
                out[hit].append({"modulo": name, "funcion": hex(function_of(im, at)), "en": hex(at), **({"escribe": True} if writes else {})})
    for n, v in out.items():
        print(f"{n:24} {hex(FUNCTIONS.get(n, GLOBALS.get(n, 0))):>9} usos={len(v):4} funciones={len({(x['modulo'], x['funcion']) for x in v}):4}",
              " ".join(sorted({x["modulo"] for x in v})))
    if len(sys.argv) > 1:
        Path(sys.argv[1]).write_text(json.dumps(out, indent=0), encoding="utf-8")


if __name__ == "__main__":
    main()
