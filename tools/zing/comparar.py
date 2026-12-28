# SPDX-License-Identifier: Apache-2.0
# Copyright (c) 2026 DQ8 Native Recomp contributors
"""Capturas dentro del juego, la original frente a las restauradas, y medida del encuadre.

  python tools/zing/comparar.py CARPETA --formato 16:9 --escena titulo|prologo --dir RESTAURADAS [--calidades 720,1080,2160] [--fps 25] [--campos 700,900]

La misma partida y los mismos campos en todas. Encuadre: la transformacion afin que lleva la original a la restaurada (cv2.findTransformECC);
sin estirar, recortar ni mover tiene que dar escalas 1 y desplazamiento 0. CARPETA contiene imagenes del juego: debe estar en captures/."""
import argparse
import json
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

import cv2
import numpy as np

RAIZ = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(RAIZ / "tests"))
import integracion_f4 as f4  # noqa: E402

PASO = 20
ESCENAS = {("4:3", "titulo"): (1270, 2300), ("16:9", "titulo"): (390, 1400), ("4:3", "prologo"): (0, 3600), ("16:9", "prologo"): (0, 3600)}


def encuadre(a, b, alto=432):
    """Escala y desplazamiento, en pixeles de una imagen de `alto` lineas, que llevan a en b."""
    ancho = round(alto * b.shape[1] / b.shape[0])
    g = [cv2.GaussianBlur(cv2.cvtColor(cv2.resize(x, (ancho, alto), interpolation=cv2.INTER_AREA), cv2.COLOR_BGR2GRAY), (0, 0), 1.5) for x in (a, b)]
    if g[0].std() < 6:
        return None
    m = np.eye(2, 3, dtype=np.float32)
    try:
        cc, m = cv2.findTransformECC(g[0], g[1], m, cv2.MOTION_AFFINE, (cv2.TERM_CRITERIA_EPS | cv2.TERM_CRITERIA_COUNT, 80, 1e-6), None, 1)
    except cv2.error:
        return None
    cx, cy = m @ np.array([ancho / 2, alto / 2, 1]) - (ancho / 2, alto / 2)
    return {"parecido": round(float(cc), 4), "escala_x": round(float(m[0, 0]), 4), "escala_y": round(float(m[1, 1]), 4), "dx": round(float(cx), 2), "dy": round(float(cy), 2)}


def main():
    p = argparse.ArgumentParser()
    p.add_argument("carpeta"), p.add_argument("--formato", default="16:9"), p.add_argument("--escena", default="titulo"), p.add_argument("--dir", required=True)
    p.add_argument("--calidades", default="720,1080,2160"), p.add_argument("--fps", default="25"), p.add_argument("--campos", default=""), p.add_argument("--api", default="d3d12")
    a = p.parse_args()
    fuera = Path(a.carpeta)
    fuera.mkdir(parents=True, exist_ok=True)
    base = Path(tempfile.mkdtemp(prefix="alchemy_comparar_"))
    desde, hasta = ESCENAS[a.formato, a.escena]
    try:
        (base / "o/principal").mkdir(parents=True)
        subprocess.run([str(f4.EXE), "tarjeta", "crear", str(base / "o/principal/tarjeta.ps2")], check=True, capture_output=True)
        nueva = ("--inicio", "nueva", "--heroe", "Eva", "--aspecto", a.formato)
        (base / "m.pad").write_text("1 0\n" if a.formato == "16:9" else "700 16384\n708 0\n900 16384\n908 0\n", newline="\n")
        if a.escena == "prologo":
            r = f4.jugar(base / "g", "--gs", "hardware", *nueva, "--grabar-mando", base / "m.pad", "--parar-tras-menus")
            desde = int((base / "m.pad").read_text().split("\n")[-2].split()[0]) + 20
        elif a.formato == "16:9":
            f4.jugar(base / "o", "--gs", "hardware", *nueva, "--parar", 2100)
        r = f4.jugar(base / "o", "--gs", "hardware", "--repetir-mando", base / "m.pad", "--guardar-estado", f"{desde}:1", "--parar", desde + 3)
        if r["rc"]:
            sys.exit(r["err"][-400:])
        tomas = {}
        for q in ["original"] + a.calidades.split(","):
            shutil.copytree(base / "o", base / q)
            (base / f"i{q}").mkdir()
            extra = () if q == "original" else ("--cinematicas", q, "--cinematicas-fps", a.fps, "--cinematicas-dir", a.dir)
            r = f4.jugar(base / q, "--gs", "hardware", "--api", a.api, "--ventana", "--volumen", "0", "--repetir-mando", base / "m.pad", "--reanudar", "1", "--parar", hasta, "--fotogramas", f"{PASO}:{base / f'i{q}'}", *extra)
            print(q, r["rc"], next((l[l.find("zing="):][:230] for l in r["out"].splitlines() if "zing=" in l), ""), flush=True)
            tomas[q] = {int(f.stem): f for f in (base / f"i{q}").glob("*.ppm")}
        medidas, hojas = [], [int(c) for c in a.campos.split(",") if c]
        for n in sorted(tomas["original"]):
            o = cv2.imread(str(tomas["original"][n]))
            for q in tomas:
                if q == "original" or n not in tomas[q]:
                    continue
                v = cv2.imread(str(tomas[q][n]))
                if v.shape[0] != int(q):
                    continue  # ahi se vio la original
                e = encuadre(o, v)
                if e:
                    medidas.append({"campo": n, "calidad": q, "tamano": f"{v.shape[1]}x{v.shape[0]}", **e})
                if n in hojas:
                    cv2.imwrite(str(fuera / f"{a.escena}_{a.formato.replace(':', 'x')}_{n}_{q}.jpg"), v, [cv2.IMWRITE_JPEG_QUALITY, 85])
            if n in hojas:
                cv2.imwrite(str(fuera / f"{a.escena}_{a.formato.replace(':', 'x')}_{n}_original.jpg"), o, [cv2.IMWRITE_JPEG_QUALITY, 85])
        # Con movimiento, original y restaurada pueden ir una imagen aparte: cuentan las que coinciden.
        for q in a.calidades.split(","):
            m = [x for x in medidas if x["calidad"] == q and x["parecido"] > 0.98]
            print(a.formato, a.escena, q, sorted({x["tamano"] for x in m}), "imagenes", len(m), {k: (round(float(np.median([x[k] for x in m])), 4), round(float(np.max(np.abs(np.array([x[k] for x in m]) - k.startswith("escala")))), 4)) for k in ("escala_x", "escala_y", "dx", "dy")} if m else "", flush=True)
        (fuera / f"encuadre_{a.escena}_{a.formato.replace(':', 'x')}.json").write_text(json.dumps(medidas, indent=1) + "\n", encoding="utf8")
    finally:
        shutil.rmtree(base, ignore_errors=True)


if __name__ == "__main__":
    main()
