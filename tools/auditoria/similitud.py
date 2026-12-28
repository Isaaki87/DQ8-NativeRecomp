# SPDX-License-Identifier: Apache-2.0
# Copyright (c) 2026 DQ8 Native Recomp contributors
"""Busca código compartido entre este repositorio y otro, sin leerlo a mano (riesgo R3).

  python -I tools/auditoria/similitud.py REFERENCIA CARPETA [CARPETA...] [--literal 25] [--forma 60] [--json F]

Tres comparaciones, sobre fragmentos seguidos de fichas del lenguaje, sin comentarios ni espacios:
  literal      las mismas palabras. Copia directa.
  forma        nombres cambiados por I y literales de texto por S; números, operadores y palabras clave, iguales. Copia con nombres nuevos.
  comentarios  ocho palabras seguidas iguales en comentarios.
Solo valen fragmentos con variedad: una fila de ceros o una lista de `case` seguidos no dice nada. No prueba que no haya copia: la hace improbable."""
import argparse
import json
import re
from collections import defaultdict
from pathlib import Path

EXT = {".c", ".cpp", ".h", ".hpp", ".inl", ".glsl", ".comp", ".frag", ".vert", ".hlsl", ".fx", ".inc", ".def"}
CLAVE = set("if else for while do switch case default break continue return struct class union enum static const constexpr inline void int unsigned signed char short long float double "
            "bool auto template typename namespace using sizeof goto true false nullptr".split())
FICHA = re.compile(r'"(?:\\.|[^"\\\n])*"|\'(?:\\.|[^\'\\\n])+\'|0[xX][0-9a-fA-F\']+[uUlL]*|\d[\d\'.]*(?:[eE][+-]?\d+)?[fFuUlL]*|[A-Za-z_]\w*|<<=|>>=|->|::|<<|>>|&&|\|\||[-+*/%&|^=!<>]=|\+\+|--|\S')
COMENTARIO = re.compile(r'//[^\n]*|/\*.*?\*/', re.S)


def numero(t):
    t = t.replace("'", "").rstrip("uUlL") if t[:2].lower() == "0x" else t.replace("'", "").rstrip("uUlLfF")
    try:
        return str(int(t, 0))
    except ValueError:
        return t


def fichas(texto):
    texto = COMENTARIO.sub(lambda m: "\n" * m.group().count("\n") or " ", texto)
    texto = re.sub(r"^[ \t]*#[ \t]*(include|pragma)[^\n]*", "", texto, flags=re.M)
    sal, linea, ant = [], 1, 0
    for m in FICHA.finditer(texto):
        linea += texto.count("\n", ant, m.start())
        ant = m.start()
        t = m.group()
        sal.append((numero(t) if t[0].isdigit() else t, linea))
    return sal


def forma(t):
    if t[0] in "\"'":
        return "S"
    return "I" if (t[0].isalpha() or t[0] == "_") and t not in CLAVE else t


def ficheros(raiz):
    raiz = Path(raiz)
    for p in sorted([raiz] if raiz.is_file() else raiz.rglob("*")):
        if p.is_file() and p.suffix.lower() in EXT and p.stat().st_size < 3_000_000 and "dxbc" not in p.name and "third_party" not in p.parts and "3rdparty" not in p.parts:
            yield p, p.read_text(encoding="utf-8", errors="replace")


def trozos(seq, n, minimo):
    for i in range(len(seq) - n + 1):
        g = tuple(seq[i:i + n])
        if len(set(g)) >= minimo:
            yield i, hash(g)


def palabras(texto):
    for m in COMENTARIO.finditer(texto):
        w = re.findall(r"[a-z0-9]+", m.group().lower())
        for i in range(len(w) - 7):
            yield " ".join(w[i:i + 8]), texto.count("\n", 0, m.start()) + 1


def main():
    a = argparse.ArgumentParser()
    a.add_argument("referencia"), a.add_argument("carpetas", nargs="+")
    a.add_argument("--literal", type=int, default=25), a.add_argument("--forma", type=int, default=60), a.add_argument("--json")
    a = a.parse_args()
    modos = {"literal": (a.literal, 10, lambda t: t), "forma": (a.forma, 14, forma)}
    mios = [(p, t, fichas(t)) for c in a.carpetas for p, t in ficheros(c)]
    busco = {m: defaultdict(list) for m in modos}
    coment = defaultdict(list)
    for k, (p, t, f) in enumerate(mios):
        for m, (n, v, fn) in modos.items():
            for i, h in trozos([fn(x) for x, _ in f], n, v):
                busco[m][h].append((k, i))
        for w, l in palabras(t):
            if len(set(w.split())) >= 6:
                coment[w].append((k, l))
    hallado = {m: defaultdict(dict) for m in modos}
    com, nref = [], 0
    for p, t in ficheros(a.referencia):
        nref += 1
        f = fichas(t)
        for m, (n, v, fn) in modos.items():
            for i, h in trozos([fn(x) for x, _ in f], n, v):
                for k, j in busco[m].get(h, ()):
                    hallado[m][(k, str(p))][j] = f[i][1]
        for w, l in palabras(t):
            for k, ml in coment.get(w, ()):
                com.append((str(mios[k][0]), ml, str(p), l, w))
    sal = {"referencia": a.referencia, "ficheros_referencia": nref, "ficheros_propios": len(mios), "fichas_propias": sum(len(f) for _, _, f in mios)}
    for m, (n, _, _) in modos.items():
        tramos = []
        for (k, q), pos in hallado[m].items():
            js = sorted(pos)
            ini = prev = js[0]
            for j in js[1:] + [None]:
                if j is None or j != prev + 1:
                    f = mios[k][2]
                    tramos.append({"propio": f"{mios[k][0].as_posix()}:{f[ini][1]}-{f[prev + n - 1][1]}", "referencia": f"{q}:{pos[ini]}", "fichas": prev - ini + n})
                    ini = j
                prev = j
        tramos.sort(key=lambda x: -x["fichas"])
        sal[m] = tramos
    sal["comentarios"] = [dict(zip(("propio", "linea", "referencia", "linea_referencia", "texto"), c)) for c in com]
    print({k: (len(v) if isinstance(v, list) else v) for k, v in sal.items()})
    for m in modos:
        print("==", m)
        for x in sal[m][:25]:
            print(f"  {x['fichas']:5} {x['propio']}  <->  {x['referencia']}")
    print("== comentarios")
    for c in sal["comentarios"][:25]:
        print("  ", c["propio"], c["linea"], "<->", c["referencia"], c["linea_referencia"], "|", c["texto"])
    if a.json:
        Path(a.json).write_text(json.dumps(sal, ensure_ascii=False, indent=1), encoding="utf-8")


main()
