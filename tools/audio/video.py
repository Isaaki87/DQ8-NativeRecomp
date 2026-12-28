#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Sonido original de los videos .MVI de la ISO del usuario.

Un .MVI es un flujo de programa MPEG-2 tapado con un XOR de 2048 bytes que se repite. Los paquetes van rellenos con ceros, asi que en
cada posicion el byte mas repetido es la clave, salvo donde todos los paquetes llevan la misma cabecera. Nada de la clave se versiona:
se deduce del disco. El sonido es PCM de 16 bits, 48 kHz y estereo, sin comprimir: sirve de referencia exacta."""
import struct
import sys
from functools import lru_cache
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
from disco import ISO, iso_recon  # noqa: E402

# Cabecera comun de los paquetes de audio en las posiciones 14 a 33 (ISO/IEC 13818-1): inicio 000001BD, longitud 0FFA, marcas, PTS y relleno FF.
HEADER = {16: 0x01, 17: 0xBD, 18: 0x0F, 19: 0xFA, 20: 0x83, 21: 0x80, 22: 0x0A, 23: 0x21, **{i: 0xFF for i in range(28, 33)}}


def videos():
    iso = iso_recon.Iso(str(ISO))
    return {n: v[:2] for n, v in iso.files.items() if n.upper().endswith(".MVI")}


def raw(where):
    with open(ISO, "rb") as f:
        f.seek(where[0] * 2048)
        return np.frombuffer(f.read(where[1]), "u1")


@lru_cache
def key():
    m = raw(videos()["/MOVIE/L5_CI_W.MVI"])
    m = m[:len(m) // 2048 * 2048].reshape(-1, 2048)
    k = np.array([np.bincount(m[:, i], minlength=256).argmax() for i in range(2048)], "u1")
    for i, v in HEADER.items():
        k[i] ^= v
    return k


def stamp(b):
    return (b[0] >> 1 & 7) << 30 | b[1] << 22 | b[2] >> 1 << 15 | b[3] << 7 | b[4] >> 1


def read(name):
    """dict con pcm [muestras, 2], pts de audio y de video (90 kHz) e imagenes"""
    a = raw(videos()[name])
    b = (a ^ np.resize(key(), len(a))).tobytes()
    o, audio, pts, picture = 0, bytearray(), {0xBD: [], 0xE0: []}, 0
    while o + 4 <= len(b):
        if b[o:o + 3] != b"\0\0\1":
            raise ValueError(f"{name}: paquete ilegible en {o:#x}")
        kind = b[o + 3]
        if kind == 0xB9:
            break
        if kind == 0xBA:
            o += 14 + (b[o + 13] & 7)
            continue
        size = struct.unpack_from(">H", b, o + 4)[0]
        p = b[o + 6:o + 6 + size]
        if kind in pts:
            if p[1] & 0x80:
                pts[kind].append(stamp(p[3:8]))
            q = p[3 + p[2]:]
            if kind == 0xBD:
                audio += q[4:]
            else:
                picture += q.count(b"\0\0\1\0")
        o += 6 + size
    out = {"frecuencia": 0, "imagenes": picture, "pts_audio": pts[0xBD], "pts_video": pts[0xE0], "pcm": np.zeros((0, 2), "<i2")}
    if audio:
        tag, _, coding, rate, channels, interleave = struct.unpack_from("<4s5I", audio)
        if (tag, coding, channels) != (b"SShd", 1, 2) or rate not in (48000, 48048):
            raise ValueError(f"{name}: sonido {tag} {coding} {rate} {channels}")
        out["frecuencia"] = rate
        size = struct.unpack_from("<I", audio, 36)[0]
        d = np.frombuffer(bytes(audio[40:40 + size]), "<i2")
        n = interleave // 2
        d = d[:len(d) // (2 * n) * 2 * n].reshape(-1, 2, n)
        out["pcm"] = d.transpose(0, 2, 1).reshape(-1, 2)
    return out


if __name__ == "__main__":
    for n in sorted(videos()):
        try:
            v = read(n)
        except ValueError as e:
            print(e)
            continue
        s, f = len(v["pcm"]) / 48000, v["imagenes"] / 25
        print(f"{n:24} imagen={f:8.2f}s sonido={s:8.2f}s declarada={v['frecuencia']}")
