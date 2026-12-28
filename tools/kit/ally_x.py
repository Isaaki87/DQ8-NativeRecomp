#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Prepara el kit privado de la ROG Ally X en build/kit_ally_x. No copia la ISO ni las partidas y no publica nada.
Los ejecutables van enlazados: tras recompilar, vuelve a crearlo.

    python tools/kit/ally_x.py [--trazas]     --trazas enlaza ademas cache/m0 (mismo disco, no ocupa mas)

Comprueba antes la puerta: M1b a cero en todas las API en la evidencia del repositorio."""
import json
import os
import shutil
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / "build/kit_ally_x"


def main():
    evidence = json.loads((ROOT / "reports/evidencia/m1b_f7_1.json").read_text(encoding="utf-8"))
    bad = [name for name, run in evidence.items() if any(c["palabras_maximo"] or c["lecturas_distintas"] for c in run["casos"])]
    needed = {a + b for a in ("vulkan", "d3d12", "d3d11") for b in ("", "_sin")} | {"warp_d3d11", "warp_d3d12"}
    if bad or needed - evidence.keys():
        raise SystemExit(f"M1b no esta cerrada: {bad or sorted(needed - evidence.keys())}")
    kept = [n for n in ("partidas", "resultados", "ISO") if (OUT / n).exists()]
    if kept:
        raise SystemExit(f"{OUT} ya se ha usado y contiene {', '.join(kept)}: muevelo antes de reconstruirlo")
    shutil.rmtree(OUT, ignore_errors=True)
    OUT.mkdir(parents=True)
    for name in ("DQ8 Native Recomp.exe", "alchemy_m1b.exe"):
        os.link(ROOT / "build/bin" / name, OUT / name)  # enlace duro: la norma prohibe duplicar motores
    for name in ("medir.ps1", "LEEME.md"):
        shutil.copy2(Path(__file__).parent / name, OUT)
    if "--trazas" in sys.argv:
        (OUT / "trazas").mkdir()
        for trace in sorted((ROOT / "cache/m0").glob("*.gs")):
            os.link(trace, OUT / "trazas" / trace.name)
    print(OUT, sum(f.stat().st_size for f in OUT.rglob("*") if f.is_file()) // 1000000, "MB")


if __name__ == "__main__":
    main()
