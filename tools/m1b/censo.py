# SPDX-License-Identifier: Apache-2.0
"""Censo M0: resume lo que escribe `alchemy_m1b --api cpu --traza T.gs --censo F.jsonl`.

    python tools/m1b/censo.py [--json SALIDA] ESCENA.jsonl...

Clases de docs/ALCHEMYGS_MULTI_RASTER.md, seccion 3, con criterio prudente: un lote solo es A si no lee el destino.
El solape se calcula con rectangulos y las primeras 256 primitivas: C es una cota superior de los rectangulos vistos."""
import collections
import json
import sys


def f(v, s, n):
    return v >> s & (1 << n) - 1


def paginas(base, ancho, psm, r):
    """Paginas de 8 KiB que toca un rectangulo de un destino de `ancho` paginas."""
    alto = 64 if psm & 2 else 32
    return {(base + y * ancho + x) & 511 for y in range(r[1] // alto, r[3] // alto + 1) for x in range(r[0] // 64, r[2] // 64 + 1)}


def pagina_textura(l):
    """Rectangulo entero de la textura: cota superior, sin mirar coordenadas."""
    t = int(l["tex0"], 16)
    psm, tbw = f(t, 20, 6), max(f(t, 14, 6), 1)
    w, h = (128, 128) if psm in (0x14, ) else (128, 64) if psm == 0x13 else (64, 64) if psm in (2, 0xA, 0x32, 0x3A) else (64, 32)
    filas, cols = max((1 << f(t, 30, 4)) // h, 1), max((1 << f(t, 26, 4)) // w, 1)
    ancho = max(tbw * 64 // w, 1)
    return {(f(t, 0, 14) // 32 + y * ancho + x) & 511 for y in range(filas) for x in range(min(cols, ancho))}


def resumir(nombre):
    c, campos, destino, tocadas = collections.Counter(), set(), None, set()
    for linea in open(nombre):
        d = json.loads(linea)
        campos.add(d["campo"])
        if "lectura" in d:
            c["lecturas"] += 1
            c["bytes leidos"] += 16 * d["lectura"]
            continue
        l = d["lote"]
        p, te, fr, z = l["prim"], int(l["test"], 16), int(l["frame"], 16), int(l["zbuf"], 16)
        n, r = l["prims"], l["rect"]
        c["lotes"] += 1
        c["primitivas"] += n
        if r[2] < r[0] or r[3] < r[1]:
            c["lotes vacios"] += 1
            continue
        color = paginas(f(fr, 0, 9), f(fr, 16, 6), f(fr, 24, 6), r)
        escribe_z = not f(z, 32, 1)
        prof = paginas(f(z, 0, 9), f(fr, 16, 6), f(z, 24, 4), r) if escribe_z or f(te, 17, 2) > 1 else set()
        tocadas |= color | (prof if escribe_z else set())
        if destino != (fr & 0x3F3F01FF, z & 0x0F0001FF):
            destino = (fr & 0x3F3F01FF, z & 0x0F0001FF)
            c["pasadas"] += 1
        mezcla, mascara = p >> 6 & 1, f(fr, 32, 32)
        if mezcla:
            a = int(l["alpha"], 16)
            forma = (f(a, 0, 2), f(a, 2, 2), f(a, 6, 2))
            c["mezcla " + {(0, 1, 1): "interpolada", (0, 2, 1): "suma", (2, 0, 1): "resta"}.get(forma, "otra")] += 1
        else:
            c["opacos"] += 1
        lee = mezcla or f(te, 14, 1) or p >> 7 & 1 or mascara not in (0, 0xFFFFFFFF)
        realimenta = p >> 4 & 1 and bool(pagina_textura(l) & (color | (prof if escribe_z else set())))
        c["clase " + ("D" if realimenta else "C" if lee and l["solape"] else "B" if lee else "A")] += 1
        if f(te, 16, 1) and (escribe_z or f(te, 17, 2) > 1):
            c["Z" + {0: "32", 1: "24", 2: "16", 10: "16S"}[f(z, 24, 4)]] += 1
    n = max(len(campos), 1)
    return {"campos": len(campos), "por campo": {k: round(v / n, 1) for k, v in sorted(c.items())}, "total": dict(sorted(c.items())), "paginas escritas distintas": len(tocadas)}


if __name__ == "__main__":
    args = sys.argv[1:]
    salida = args[1] if args[:1] == ["--json"] else None
    res = {a.replace("\\", "/").split("/")[-1].split(".")[0]: resumir(a) for a in (args[2:] if salida else args)}
    claves = sorted({k for r in res.values() for k in r["por campo"]})
    print("por campo".ljust(22), *(n[:11].rjust(11) for n in res))
    for k in claves:
        print(k.ljust(22), *(str(r["por campo"].get(k, 0)).rjust(11) for r in res.values()))
    print("paginas distintas".ljust(22), *(str(r["paginas escritas distintas"]).rjust(11) for r in res.values()))
    if salida:
        open(salida, "w", encoding="utf-8", newline="\n").write(json.dumps(res, ensure_ascii=False, indent=1) + "\n")
