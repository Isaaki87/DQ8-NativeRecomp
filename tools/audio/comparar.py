#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Compara lo que genera la SPU2 en una partida con el sonido original del disco, descodificado aparte.

    python tools/audio/comparar.py CAPTURA.wav LECTURAS.txt SALIDA.json

CAPTURA y LECTURAS salen de alchemy_lab (--audio, --lecturas): las lecturas dicen que pista leyo el juego y en que muestra. Cada pista se
busca en la captura a partir de ahi. Musica y videos se comparan muestra a muestra; las voces se remuestrean de 32 a 48 kHz como hace el juego. El informe solo
lleva medidas: ni una muestra del juego."""
import bisect
import json
import sys
import wave
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
import disco  # noqa: E402
import video  # noqa: E402

RATE = 48000


def owner(table, sector):
    i = bisect.bisect_right(table, (sector, 1 << 60, "")) - 1
    return table[i][2] if i >= 0 and sector < table[i][1] else None


def starts(path):
    """[(muestra de la primera lectura seguida, nombre, fraccion de la pista en la que empieza)]"""
    tracks = disco.tracks()
    table = sorted((o // 2048, (o + z + 2047) // 2048, n) for n, (o, z) in tracks.items() if n.endswith(".mwv"))
    table += [(s, s + (z + 2047) // 2048, n) for n, (s, z) in video.videos().items()]
    table.sort()
    seen, out = {}, []
    for line in open(path):
        at, sector, _ = map(int, line.split())
        name = owner(table, sector)
        if not name or not at:
            continue
        first = next(a for a, b, n in table if n == name)
        if (name not in seen or sector == first) and at - seen.get(name, -RATE * 9) > RATE:  # nueva, u otra vez desde el principio
            out.append((at, name, (sector - first) / next(b - a for a, b, n in table if n == name)))
        seen[name] = at
    return out, tracks


def upsample(x, phase):
    """32 a 48 kHz como lo hace el juego: la muestra anterior, sin interpolar, avanzando 2730/4096. Es 32000/48000 truncado a 12 bits, asi
    que las voces duran un 0,0244 % mas que las originales tambien en la consola. Empieza en 0 o en media muestra (2048)."""
    return x[np.arange(int((len(x) - 2) * 4096 / 2730)) * 2730 + phase >> 12]


def locate(game, ref, lo, hi, skip=0):
    """(posicion en la captura de la muestra 0 de ref, parecido) con un tramo audible de ref a partir de skip"""
    size = min(len(ref), RATE)
    power = np.convolve((ref[skip:] ** 2).sum(1), np.ones(4800), "valid")[::4800]
    loud = skip + int(np.argmax(power > power.max() * 0.05)) * 4800
    probe = ref[loud:loud + size]
    area = game[max(lo + loud, 0):hi + loud + size]
    if len(area) < len(probe) + 16:
        return None, 0
    n = 1 << int(np.ceil(np.log2(len(area) + len(probe))))
    f = np.fft.rfft(area.mean(1), n) * np.conj(np.fft.rfft(probe.mean(1), n))
    c = np.fft.irfft(f, n)[:len(area) - len(probe)]
    # Parecido, no producto: si no, gana lo que suene mas fuerte
    m = area.mean(1)
    energy = np.concatenate([[0], np.cumsum(m ** 2)])
    c = c / np.sqrt(energy[len(probe):-1] - energy[:-len(probe) - 1] + len(probe) * 100.0)
    k = int(np.argmax(c))
    y = area[k:k + len(probe)].mean(1)
    corr = float(np.corrcoef(y, probe.mean(1))[0, 1]) if y.std() else 0.0
    return max(lo + loud, 0) + k - loud, corr


def compare(game, ref, at, step=RATE // 2):
    """Tramo a tramo: ganancia y error. Un tramo sin otros sonidos encima deja solo el redondeo: parecido 0,99999."""
    out = []
    for s in range(0, min(len(ref), len(game) - at) - step + 1, step):
        if at + s < 0:
            continue
        x, y = ref[s:s + step].ravel(), game[at + s:at + s + step].ravel()
        if x.std() < 30 or y.std() < 5:
            continue
        gain, offset = np.polyfit(x, y, 1)
        e = y - gain * x - offset
        out.append((s, gain, float(np.abs(e).max()), float(e.std()), float(np.corrcoef(x, y)[0, 1])))
    return out


def main():
    wav, reads, target = sys.argv[1:4]
    with wave.open(wav) as w:
        game = np.frombuffer(w.readframes(1 << 30), "<i2").reshape(-1, 2).astype(np.float64)
    report = {"segundos": len(game) / RATE, "pico": float(np.abs(game).max()), "muestras_saturadas": int((np.abs(game) >= 32767).sum()), "pistas": []}
    found, tracks = starts(reads)
    for at, name, begun in found:
        info = {}
        if name.endswith(".MVI"):
            ref = video.read(name)["pcm"].astype(np.float64)
            kind = "video"
        else:
            pcm, info = disco.decode(name, tracks[name])
            ref = np.repeat(pcm, 2, 1).astype(np.float64) if info["canales"] == 1 else pcm.astype(np.float64)
            kind = "musica" if "bgm" in name else "voz"
        if not len(ref):
            report["pistas"].append({"nombre": name, "clase": kind, "lectura": at, "mudo": True})
            continue
        options = [upsample(ref, 0), upsample(ref, 2048)] if kind == "voz" else [ref]
        (where, corr), ref = max(((locate(game, x, at - RATE // 2 - int(begun * len(x)), min(at + (90 if kind == "musica" else 6) * RATE, len(game)), int(begun * len(x))), x) for x in options), key=lambda o: o[0][1])
        row = {"nombre": name, "clase": kind, "lectura": at, "original_s": round(info["muestras"] / info["frecuencia"] if kind != "video" else len(ref) / RATE, 3), "parecido": round(corr, 4)}
        if where is not None and corr > 0.2:
            parts = compare(game, ref, where)
            clean = [p for p in parts if p[4] > 0.99999]
            row.update(inicio=where, retraso_ms=round((where - at) / 48, 1), tramos=len(parts), tramos_limpios=len(clean))
            # Deriva: el mismo encaje, buscado de nuevo en el ultimo tramo que sono
            heard = [p for p in parts if p[4] > 0.5]
            if heard:
                s = heard[-1][0]
                a, _ = (None, 0) if len(ref[s:s + RATE // 2]) < RATE // 2 else locate(game, ref[s:s + RATE // 2], where + s - 480, where + s + 480)
                row.update(sono_hasta_s=round((s + RATE // 2) / RATE, 1), desfase_al_final=None if a is None else int(a - where - s), parecido_mejor=round(max(p[4] for p in parts), 5))
            if clean:
                g = [p[1] for p in clean]
                row.update(ganancia=[round(float(min(g)), 4), round(float(max(g)), 4)], error_max=round(max(p[2] for p in clean), 2), error_rms=round(max(p[3] for p in clean), 2))
        report["pistas"].append(row)
        print({k: v for k, v in row.items() if k != "lectura"}, flush=True)
    Path(target).write_text(json.dumps(report, indent=1, ensure_ascii=False) + "\n", encoding="utf-8", newline="\n")


if __name__ == "__main__":
    main()
