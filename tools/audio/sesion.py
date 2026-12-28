#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Resume una sesion medida con --medir-audio: cortes, latencia, deriva y CPU del sonido.

    python tools/audio/sesion.py MEDIDAS.txt [SALIDA.json]"""
import json
import sys
from pathlib import Path

COLUMNS = ["campo", "ns", "recibidas", "entregadas", "vacios", "silencio", "recortes", "perdidas", "cola_ms", "correccion_ppm", "tarjeta_ms", "reloj_tarjeta_ppm",
           "cpu_hilo_ms", "tarjeta_sin_datos", "spu2_ms", "campos_descartados"]


def summary(path):
    rows = [dict(zip(COLUMNS, map(float, line.split()))) for line in Path(path).read_text().splitlines() if len(line.split()) == len(COLUMNS)]
    rows = rows[2:]  # los dos primeros segundos son de llenado
    a, b = rows[0], rows[-1]
    seconds = (b["ns"] - a["ns"]) / 1e9
    queue, card = sorted(r["cola_ms"] for r in rows), [r["tarjeta_ms"] for r in rows]
    pick = lambda v, p: round(v[min(len(v) - 1, int(p * len(v)))], 1)
    fixes = sorted(r["correccion_ppm"] for r in rows)
    received, played = b["recibidas"] - a["recibidas"], b["entregadas"] - a["entregadas"]
    return {
        "segundos": round(seconds, 1), "campos_por_segundo": round((b["campo"] - a["campo"]) / seconds, 4), "campos_descartados": int(b["campos_descartados"] - a["campos_descartados"]),
        "vacios": int(b["vacios"] - a["vacios"]), "silencio_ms": round((b["silencio"] - a["silencio"]) / 48, 1), "recortes": int(b["recortes"] - a["recortes"]),
        "tarjeta_sin_datos": int(b["tarjeta_sin_datos"] - a["tarjeta_sin_datos"]),
        "cola_ms": {"minimo": round(queue[0], 1), "mediana": pick(queue, 0.5), "maximo": round(queue[-1], 1)}, "tarjeta_ms": round(sum(card) / len(card), 1),
        "latencia_total_ms": round(pick(queue, 0.5) + sum(card) / len(card), 1),
        "deriva_entre_relojes_ppm": round((received / played - 1) * 1e6, 1), "deriva_sin_corregir_ms": round((received - played) / 48, 1),
        "deriva_acumulada_ms": round(b["cola_ms"] - a["cola_ms"], 2), "correccion_ppm": [round(fixes[0]), round(fixes[len(fixes) // 2]), round(fixes[-1])],
        "cpu_hilo_audio_por_ciento_de_un_nucleo": round((b["cpu_hilo_ms"] - a["cpu_hilo_ms"]) / seconds / 10, 3),
        "cpu_spu2_por_ciento_de_un_nucleo": round((b["spu2_ms"] - a["spu2_ms"]) / seconds / 10, 3)}


if __name__ == "__main__":
    out = summary(sys.argv[1])
    text = json.dumps(out, indent=1, ensure_ascii=False)
    print(text)
    if len(sys.argv) > 2:
        Path(sys.argv[2]).write_text(text + "\n", encoding="utf-8", newline="\n")
