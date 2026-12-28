#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Distancia entre imagen y sonido en un video del juego.

    python tools/audio/sincronia.py /MOVIE/P01_W.MVI CAPTURA.wav FOTOGRAMAS PRIMER_CAMPO [SALIDA.json]

CAPTURA (--audio) y FOTOGRAMAS (--fotogramas 1:DIR) salen de la misma ejecucion de alchemy_lab, que empieza en PRIMER_CAMPO. El sonido se busca
en la captura muestra a muestra. La imagen, por el tamano de cada imagen codificada: donde la escena cambia mucho, la imagen ocupa mas, y
en pantalla cambia a la vez. Solo da la distancia; que sea la de una PS2 no se puede saber sin una grabacion."""
import json
import re
import struct
import sys
import wave
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
import comparar  # noqa: E402
import video  # noqa: E402

FIELD = 960


def coded(name):
    """[(orden de presentacion, tipo, bytes)] de cada imagen MPEG-2"""
    a = video.raw(video.videos()[name])
    b = (a ^ np.resize(video.key(), len(a))).tobytes()
    o, stream = 0, bytearray()
    while o + 4 <= len(b) and b[o + 3] != 0xB9:
        if b[o + 3] == 0xBA:
            o += 14 + (b[o + 13] & 7)
            continue
        size = struct.unpack_from(">H", b, o + 4)[0]
        if b[o + 3] == 0xE0:
            stream += b[o + 9 + b[o + 8]:o + 6 + size]
        o += 6 + size
    v = bytes(stream)
    marks = [(m.start(), v[m.start() + 3]) for m in re.finditer(b"\0\0\1[\0\xb8\xb3]", v)] + [(len(v), 0xB8)]
    out, group, count = [], 0, 0
    for (p, kind), (q, _) in zip(marks, marks[1:]):
        if kind == 0xB8:
            group = count
        elif kind == 0:
            out.append((group + (v[p + 4] << 2 | v[p + 5] >> 6), v[p + 5] >> 3 & 7, q - p))
            count += 1
    return sorted(out)


def picture(path):
    b = path.read_bytes()
    m = re.match(rb"P6\s+(\d+)\s+(\d+)\s+255\s", b)
    return np.frombuffer(b, "u1", offset=m.end()).reshape(int(m[2]), int(m[1]), 3)[::4, ::4].astype("i2")


def main():
    name, wav, frames, first = sys.argv[1], sys.argv[2], Path(sys.argv[3]), int(sys.argv[4])
    with wave.open(wav) as w:
        game = np.frombuffer(w.readframes(1 << 30), "<i2").reshape(-1, 2).astype(np.float64)
    where, same = comparar.locate(game, video.read(name)["pcm"].astype(np.float64), -RANGE, len(game))
    sound = first + where / FIELD
    kinds = coded(name)
    size = np.log(np.array([s for *_, s in kinds], float))
    for t in (1, 2, 3):  # las imagenes completas ocupan siempre mas: se compara dentro de cada tipo
        chosen = np.array([k == t for _, k, _ in kinds])
        size[chosen] -= size[chosen].mean() if chosen.any() else 0
    files = sorted(frames.glob("*.ppm"))
    start, change, before = int(files[0].stem[-8:]), [0.0], picture(files[0])
    for f in files[1:]:
        now = picture(f)
        change.append(float(np.abs(now - before).mean()))
        before = now
    change, found = np.array(change), []
    for at in range(int(sound) - 30, int(sound) + 80):
        f = at + 2 * np.arange(len(size)) - start
        ok = (f >= 0) & (f + 1 < len(change))
        if ok.sum() >= 100:
            found.append((float(np.corrcoef(np.log(np.maximum(change[f[ok]], change[f[ok] + 1]) + 0.05), size[ok])[0, 1]), at))
    found.sort(reverse=True)
    out = {"video": name, "campos": [start, start + len(files)], "parecido_sonido": round(same, 5), "sonido_empieza": round(sound, 2), "imagen_empieza": found[0][1],
           "imagen_menos_sonido_ms": round((found[0][1] - sound) * 20, 1), "encaje_imagen": round(found[0][0], 3), "siguiente_encaje": round(found[1][0], 3)}
    print(json.dumps(out, indent=1))
    if len(sys.argv) > 5:
        Path(sys.argv[5]).write_text(json.dumps(out, indent=1) + "\n", encoding="utf-8", newline="\n")


RANGE = comparar.RATE * 2

if __name__ == "__main__":
    main()
