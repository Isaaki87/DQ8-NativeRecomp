#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Saca de la ISO PAL a generated/ el ELF y los overlays MWo3, y comprueba sus SHA-256. generated/ no se versiona."""
import hashlib
import json
import sys
from pathlib import Path

RAIZ = Path(__file__).resolve().parent.parent.parent
sys.path.insert(0, str(RAIZ / "tools" / "recon"))
from iso_recon import Iso  # noqa: E402


def main(disco=RAIZ / "ISO" / "DQVIII.iso", generado=RAIZ / "generated"):
    registro = json.loads((RAIZ / "reports" / "reconocimiento_pal.json").read_text(encoding="utf-8"))
    iso = Iso(Path(disco))
    piezas = [("/SLES_539.74", registro["elf"]["sha256"], "SLES_539.74.elf")]
    for o in registro["overlays"]:  # el recompilador espera <dirección>_<nombre>.bin
        piezas.append((o["fichero"], o["sha256"], f"overlays/{int(o['carga'], 16):x}_{Path(o['fichero']).stem}.bin"))
    datos = [(iso.get(f), sha, d) for f, sha, d in piezas]
    for b, sha, d in datos:
        if hashlib.sha256(b).hexdigest() != sha:
            sys.exit(f"{d} no coincide con lo registrado de SLES-53974: no se escribe nada")
    for b, _, d in datos:
        p = Path(generado) / d
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_bytes(b)
        print(d, len(b))


if __name__ == "__main__":
    main()
