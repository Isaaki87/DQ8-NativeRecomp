#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Respuesta al mando: del campo en que se pulsa a la primera imagen presentada que lo muestra, en modo original y en Modo PC.
Uso: python tools/lab60/respuesta.py SALIDA.json --estado E --desde CAMPO --tarjeta T [--boton MASCARA] [--api d3d12] [--escala 4]

1. Sin ventana y repetible: la misma partida con y sin una pulsacion en el campo P. La primera imagen distinta es la primera respuesta;
   "completa" es la primera que cambia tanto como la primera del modo original (el Modo PC empieza por un trozo del movimiento).
2. En ventana, a tiempo real: instante de cada campo y de cada presentacion. Con lo anterior sale la espera de cada campo.
No incluye el mando fisico, la cola de Windows ni el monitor, que son iguales en los dos modos. Las imagenes son datos del juego: se borran."""
import argparse, json, shutil, statistics as st, subprocess, sys, tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

RAIZ = Path(__file__).resolve().parents[2]
LAB = RAIZ / "build/bin/alchemy_lab.exe"
MODOS = {"original": None, "pc30": 30, "pc40": 40, "pc50": 50, "pc60": 60}
ANTES, DESPUES = 24, 16  # campos alrededor de la pulsacion


def lanza(a, extra):
    cmd = [str(LAB), "--elf", "generated/SLES_539.74.elf", "--iso", "ISO/DQVIII.iso", "--cpu", "avx2", "--vu1", "1", "--estado", a.estado, "--tarjeta", a.tarjeta, "--gs", a.api, "--escala", str(a.escala)] + extra
    q = subprocess.run(cmd, cwd=RAIZ, capture_output=True, text=True, errors="replace")
    if q.returncode:
        sys.exit("fallo: " + " ".join(extra) + "\n" + q.stderr[-500:])
    return q.stdout


def pixeles(path):
    return path.read_bytes().split(b"\n", 3)[3]


def cambio(x, y):
    """Pixeles que cambian de verdad (mas de 8 niveles de verde), en tantos por mil."""
    g, h = x[1::3], y[1::3]
    return 0.0 if g == h else sum(abs(i - j) > 8 for i, j in zip(g, h)) * 1000 / len(g)


def main():
    p = argparse.ArgumentParser()
    p.add_argument("salida"), p.add_argument("--estado", required=True), p.add_argument("--desde", type=int, required=True), p.add_argument("--tarjeta", required=True)
    p.add_argument("--boton", type=lambda v: int(v, 0), default=0x800), p.add_argument("--api", default="d3d12"), p.add_argument("--escala", type=int, default=4)
    p.add_argument("--modos", default=",".join(MODOS)), p.add_argument("--campos", type=int, default=400)
    a = p.parse_args()
    modos = {m: MODOS[m] for m in a.modos.split(",")}
    tmp = Path(tempfile.mkdtemp(prefix="respuesta_"))
    try:
        centro = a.desde + ANTES + a.desde % 2
        pulsaciones = {"nada": None, 0: centro, 1: centro + 1}
        (tmp / "nada.pad").write_text(f"{a.desde + 1} 0\n")
        for k, c in pulsaciones.items():
            if c:
                (tmp / f"{k}.pad").write_text(f"{a.desde + 1} 0\n{c} {a.boton}\n")

        def fuera(t):
            modo, k = t
            d = tmp / f"{modo}_{k}"
            d.mkdir()
            extra = ["--fotogramas", f"1:{d}"] if modos[modo] is None else ["--cadencia", str(modos[modo]), "--imagenes", f"{centro - 4}:{centro + DESPUES}:{d}"]
            lanza(a, ["--mando", str(tmp / f"{k}.pad"), "--parar", str(centro + DESPUES + 2)] + extra)
            return modo, k, {int("".join(filter(str.isdigit, f.stem))): f for f in d.iterdir()}

        with ThreadPoolExecutor(4) as pool:
            hechas = {(m, k): v for m, k, v in pool.map(fuera, [(m, k) for m in modos for k in pulsaciones])}
        res = {}
        for modo, fps in modos.items():
            res[modo] = {}
            for k in (0, 1):
                fijo, movido = hechas[modo, "nada"], hechas[modo, k]
                serie = [(n, cambio(pixeles(fijo[n]), pixeles(movido[n]))) for n in sorted(fijo) if n in movido and (n if fps is None else n * 50 / fps) >= pulsaciones[k] - 2]
                res[modo][k] = serie
        salida = {"estado": Path(a.estado).name, "api": a.api, "escala": a.escala, "boton": a.boton, "modos": {}}
        for modo, fps in modos.items():
            log = tmp / f"{modo}.txt"
            extra = [] if fps is None else ["--cadencia", str(fps)]
            texto = lanza(a, ["--mando", str(tmp / "nada.pad"), "--parar", str(a.desde + a.campos), "--ventana", "1", "--presentadas", str(log)] + extra)
            campos, imagenes = {}, []
            for l in log.read_text().splitlines():
                que, ns, n = l.split()
                if que == "campo":
                    campos[int(n)] = int(ns)
                else:
                    imagenes.append((int(n), int(ns)))
            fila = {}
            for clase in ("primera", "completa"):
                esperas = []
                for k in (0, 1):
                    listo = next((v for _, v in res["original"][k] if v > 0.5), None)
                    umbral = 0.5 if clase == "primera" else listo * 0.95
                    n0 = next((n for n, v in res[modo][k] if v > umbral), None)
                    if n0 is None:
                        sys.exit(f"{modo}: la pulsacion no se ve; otro boton o mas campos")
                    c0 = pulsaciones[k]
                    for c in range(a.desde + 60 + (c0 - a.desde - 60) % 2, a.desde + a.campos - 40, 2):
                        # Los instantes del Modo PC se repiten cada 50 campos: solo se comparan los que caen en el mismo sitio.
                        if fps is None:
                            n = n0 + c - c0
                        else:
                            paso = (c - c0) * fps
                            if paso % 50:
                                continue
                            n = n0 + paso // 50
                        t = next((ns for i, ns in imagenes if i >= n), None)
                        if t and c in campos:
                            esperas.append((t - campos[c]) / 1e6)
                fila[clase] = {"muestras": len(esperas), "media_ms": round(st.mean(esperas), 1), "p95_ms": round(sorted(esperas)[int(len(esperas) * .95)], 1)}
            fila["serie"] = {str(k): [[n, round(v, 1)] for n, v in res[modo][k][:12]] for k in (0, 1)}
            fila["ventana"] = next((l for l in texto.splitlines() if l.startswith("ventana ")), "")
            salida["modos"][modo] = fila
            print(f"{modo:9} primera {fila['primera']['media_ms']:6.1f} ms (p95 {fila['primera']['p95_ms']:6.1f})   completa {fila['completa']['media_ms']:6.1f} ms (p95 {fila['completa']['p95_ms']:6.1f})  n={fila['primera']['muestras']}", flush=True)
        Path(a.salida).write_text(json.dumps(salida, indent=1), encoding="utf-8")
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


main()
