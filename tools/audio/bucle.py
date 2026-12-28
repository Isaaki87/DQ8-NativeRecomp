#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Comprueba que una musica repite donde dice el disco: python tools/audio/bucle.py CAPTURA.wav bg_006 [EVIDENCIA.json]

La captura (alchemy_lab --audio, con PS2_SPU2_MUTE=voices) debe empezar con la musica sonando y pasar del final de la pista."""
import json
import sys
import wave
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
import disco  # noqa: E402

RATE = 48000


def main():
    with wave.open(sys.argv[1]) as w:
        game = np.frombuffer(w.readframes(1 << 30), "<i2").reshape(-1, 2).astype(np.float64)
    tracks = disco.tracks()
    name = next(n for n in tracks if n.endswith(sys.argv[2] + ".mwv"))
    track, info = disco.decode(name, tracks[name])
    track, size, loop = track.astype(np.float64), len(track), info["bucle"]
    n = 1 << int(np.ceil(np.log2(size + RATE)))
    first = game[:RATE]
    at = int(np.argmax(np.fft.irfft(np.fft.rfft(track.mean(1), n) * np.conj(np.fft.rfft(first.mean(1), n)), n)[:size - RATE]))
    gain = float((track[at:at + RATE] * first).sum() / (track[at:at + RATE] ** 2).sum())
    end = size - at
    if end + RATE > len(game):
        raise SystemExit("la captura no llega al bucle")
    out = {"pista": sys.argv[2], "bucle_segun_el_disco": loop, "cruce_en_la_captura_s": round(end / RATE, 3)}
    for part, a, b in (("segundo_anterior", end - RATE, end), ("cruce_de_10_ms", end - 240, end + 240), ("despues", end, min(end + 10 * RATE, len(game)))):
        t = np.arange(a, b) + at
        found = [(float(np.abs(game[a:b] - gain * track[np.where(t < size, np.minimum(t, size - 1), (t - size + loop + d) % size)]).max()), abs(d), d) for d in range(-40, 41)]
        out[part] = {"error_max": round(min(found)[0], 2), **({} if a < end and b == end else {"desfase_muestras": min(found)[2]})}
    print(json.dumps(out, indent=1))
    if len(sys.argv) > 3:
        p = Path(sys.argv[3])
        whole = json.loads(p.read_text(encoding="utf-8")) if p.exists() else {}
        whole["bucle"] = out
        p.write_text(json.dumps(whole, indent=1, ensure_ascii=False) + "\n", encoding="utf-8", newline="\n")


if __name__ == "__main__":
    main()
