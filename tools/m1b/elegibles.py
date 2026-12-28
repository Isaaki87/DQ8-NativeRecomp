"""Que lotes del censo M0 podria mezclar el hardware fijo sin perder exactitud, y que se lo impide a los demas.

    python tools/m1b/elegibles.py [--json SALIDA] ESCENA.jsonl...

Es una cota por estado, no una prueba: aplica las reglas de la auditoria Multi-Raster, seccion 11 (sumas y restas con el producto
truncado en el shader, profundidad Z24/Z16 en D32F). No mira si la escena alterna profundidad propia y profundidad leida como textura.
"""
import collections
import json
import pathlib
import sys


def f(v, s, n):
    return v >> s & (1 << n) - 1


def reason(b):
    prim, alpha, test = int(str(b["prim"]), 10), int(b["alpha"], 16), int(b["test"], 16)
    frame, zbuf = int(b["frame"], 16), int(b["zbuf"], 16)
    if b["clase"] == 3:
        return "lee lo que dibuja o lo recien dibujado"
    if f(test, 14, 1):
        return "prueba de alfa del destino"
    blend, mask, fmt = f(prim, 6, 1), f(frame, 32, 32), f(frame, 24, 6)
    if fmt not in (0, 1):
        return "color de 16 bits"
    if any(mask >> 8 * i & 255 not in (0, 255) for i in range(4 if fmt == 0 else 3)):
        return "mascara parcial"
    kept = mask & 0xFFFFFF == 0xFFFFFF
    if blend and not kept:
        a, bb, c, d = (f(alpha, 2 * i, 2) for i in range(4))
        if c == 1:
            return "factor del alfa del destino"
        if (a, bb, d) not in ((0, 2, 1), (2, 0, 1)):
            return "mezcla que multiplica el destino"
    ate, atst, afail = f(test, 0, 1), f(test, 1, 3), f(test, 12, 2)
    if ate and atst != 1 and afail != 0 and not (afail == 1 and f(zbuf, 32, 1)):
        return "prueba de alfa que separa color y profundidad"
    ztest = f(test, 16, 1) and f(test, 17, 2) != 1
    if f(zbuf, 24, 4) == 0 and (ztest or not f(zbuf, 32, 1)):
        return "profundidad de 32 bits"
    return "posible: con prueba de profundidad" if ztest else "posible: sin prueba de profundidad"


def main():
    args = sys.argv[1:]
    target = args.pop(0) and args.pop(0) if args[:1] == ["--json"] else None
    out = {}
    for name in args:
        batches, prims, groups = collections.Counter(), collections.Counter(), collections.Counter()
        for line in open(name, encoding="utf-8"):
            row = json.loads(line)
            if "lote" in row:
                why = reason(row["lote"])
                batches[why] += 1
                prims[why] += row["lote"]["prims"]
                groups[why] += max(row["lote"].get("grupos", 1) - 1, 0)  # barreras internas sin orden de pixel
        out[pathlib.Path(name).stem] = {why: {"lotes_%": round(100 * n / batches.total(), 1), "primitivas_%": round(100 * prims[why] / prims.total(), 1),
                                              "barreras_internas_%": round(100 * groups[why] / max(groups.total(), 1), 1)}
                                        for why, n in batches.most_common()}
    for scene, rows in out.items():
        print("\n" + scene)
        for why, r in rows.items():
            print(f"  {why:48}{r['lotes_%']:7.1f} % lotes{r['primitivas_%']:7.1f} % primitivas{r['barreras_internas_%']:7.1f} % barreras internas")
    if target:
        pathlib.Path(target).write_text(json.dumps(out, indent=1, ensure_ascii=False), encoding="utf-8")


if __name__ == "__main__":
    main()
