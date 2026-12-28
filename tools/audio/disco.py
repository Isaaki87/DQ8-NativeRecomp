#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Pistas de audio de la ISO PAL y su descodificacion de referencia, ajena al juego. Lo descodificado queda en cache/audio (no se versiona).

    python tools/audio/disco.py                  lista las pistas de musica"""
import os
import re
import subprocess
import sys
from pathlib import Path

import numpy as np

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools/recon"))
import iso_recon  # noqa: E402

ISO, ELF, CACHE = ROOT / "ISO/DQVIII.iso", ROOT / "generated/SLES_539.74.elf", ROOT / "cache/audio"


def tracks():
    """{nombre: (desplazamiento, bytes)} de DATA2.DAT"""
    iso = iso_recon.Iso(str(ISO))
    base = iso.files["/DATA2.DAT"][0]
    return {n: ((base + s) * 2048, z) for n, s, z in iso_recon.parse_hd6(iso.get("/DATA2.HD6")) if n.strip()}


def decode(name, where):
    """(PCM int16 [muestras, canales], datos)"""
    CACHE.mkdir(parents=True, exist_ok=True)
    out = CACHE / f"{name.replace(chr(92), '_')}.{os.getpid()}.pcm"  # uno por proceso: se borra al leerlo
    r = subprocess.run([str(ROOT / "build/bin/alchemy_mwv.exe"), str(ELF), str(ISO), *map(str, where), str(out)], capture_output=True, text=True)
    if r.returncode:
        raise SystemExit(r.stderr)
    info = {k: float(v) if "." in v else int(v) for k, v in re.findall(r"(\w+)=(\S+)", r.stdout)}
    pcm = np.fromfile(out, "<i2").reshape(-1, info["canales"])
    out.unlink()
    return pcm, info


if __name__ == "__main__":
    t = tracks()
    for n, (_, z) in sorted(t.items()):
        if "bgm" in n:
            print(n, z)
