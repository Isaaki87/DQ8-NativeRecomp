# SPDX-License-Identifier: Apache-2.0
"""Agrupa por estado GS lo que escribe `alchemy_m1b --lotes`: que tipo de lote crea cada divergencia."""
import collections, json, sys

def f(v, s, n): return (v >> s) & ((1 << n) - 1)

def rasgos(l):
    p, t1 = l["prim"], int(l["tex1"], 16); tme = p >> 4 & 1
    mip = tme and f(t1, 2, 3) and f(t1, 6, 3) >= 2
    te, z = int(l["test"], 16), int(l["zbuf"], 16)
    return " ".join(filter(None, [
        {3: "tri", 4: "tri", 5: "tri", 6: "sprite", 0: "punto", 1: "linea", 2: "linea"}[p & 7],
        ("uv" if p >> 8 & 1 else "stq") if tme else "sin-textura", "mip" if mip else "", "lin" if tme and t1 >> 5 & 1 else "",
        "gouraud" if p >> 3 & 1 else "", "niebla" if p >> 5 & 1 else "", "mezcla" if p >> 6 & 1 else "",
        f"ztst{f(te, 17, 2)}" if te >> 16 & 1 else "", "" if z >> 32 & 1 else "escribe-z", f"fmt{f(int(l['frame'], 16), 24, 6)}"]))

for nombre in sys.argv[1:]:
    c = collections.defaultdict(lambda: [0] * 8)
    for linea in open(nombre):
        d = json.loads(linea)
        r = c[" + ".join(sorted({rasgos(l) for l in d["lotes"]}))]
        r[0] += 1; r[1] += d["palabras"] > 0; r[2] += d["palabras"]; r[3] += d["uno"]; r[4] += d["hasta8"]; r[5] += d["mas"]; r[6] += d["z"]; r[7] += d["fuera"]
    print(nombre.split("/")[-1], "\n paquetes distintos palabras  a±1  <=8  >8  z  fuera  estado")
    for k, r in sorted(c.items(), key=lambda x: -x[1][2] - x[1][6])[:16]: print(" ".join(f"{n:8d}" for n in r), k[:230])
