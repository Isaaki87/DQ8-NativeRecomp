#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Modo PC en ventana y a tiempo real: imagenes de verdad presentadas, renuncias, campos tarde y cortes de sonido.
Uso: python tools/lab60/ventana.py SALIDA.json NOMBRE=ESTADO:DESDE[:MANDO]... --tarjeta T [--fps original,30,40,50,60] [--api d3d12,...]
        [--escala 4,8] [--nucleos 4] [--segundos 7]
De uno en uno y sin nada mas en marcha: es una medida de tiempo real. El juego va bien si campos_tarde, vacios y recortes son 0."""
import argparse, ctypes, json, re, subprocess, sys
from pathlib import Path

RAIZ = Path(__file__).resolve().parents[2]


def main():
    p = argparse.ArgumentParser()
    p.add_argument("salida"), p.add_argument("escenas", nargs="+"), p.add_argument("--tarjeta", required=True), p.add_argument("--fps", default="original,30,40,50,60")
    p.add_argument("--api", default="d3d12"), p.add_argument("--escala", default="4"), p.add_argument("--nucleos", type=int, default=4), p.add_argument("--segundos", type=float, default=7)
    p.add_argument("--exe", default=str(RAIZ / "build/bin/alchemy_lab.exe"))
    a = p.parse_args()
    filas = []
    for escena in a.escenas:
        nombre, resto = escena.split("=", 1)
        x = re.fullmatch(r"(.+?):(\d+)(?::(.+))?", resto)
        for api in a.api.split(","):
            for escala in a.escala.split(","):
                for fps in a.fps.split(","):
                    cmd = [a.exe, "--elf", "generated/SLES_539.74.elf", "--iso", "ISO/DQVIII.iso", "--cpu", "avx2", "--vu1", "1", "--estado", x[1], "--tarjeta", a.tarjeta, "--gs", api, "--escala", escala,
                           "--ventana", "1", "--parar", str(int(x[2]) + round(a.segundos * 50))]
                    cmd += (["--mando", x[3]] if x[3] else []) + ([] if fps == "original" else ["--cadencia", fps])
                    q = subprocess.Popen(cmd, cwd=RAIZ, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True, errors="replace")
                    if a.nucleos:  # un hilo por nucleo fisico
                        ctypes.windll.kernel32.SetProcessAffinityMask(ctypes.c_void_p(int(q._handle)), ctypes.c_size_t(sum(1 << 2 * i for i in range(a.nucleos))))
                    out = q.communicate()[0]
                    lee = lambda linea: dict(re.findall(r"(\w+)=([\d.]+)", next((l for l in out.splitlines() if l.startswith(linea)), "")))
                    s, v, m = lee("sonido "), lee("ventana "), lee("motor=")
                    if q.returncode or not s:
                        sys.exit(f"fallo {nombre} {api} {fps}: {out[-300:]}")
                    fila = {"escena": nombre, "api": api, "escala": int(escala) / 4, "fps": fps, "nucleos": a.nucleos, "campos": int(s["campos"]), "campos_tarde": int(s["tarde"]), "peor_campo_ms": float(s["peor_retraso_ms"]),
                            "vacios": int(s["vacios"]), "silencio_ms": float(s["silencio_ms"]), "recortes": int(s["recortes"])}
                    if v:
                        fila |= {"imagenes_s": round(int(v["presentadas"]) / (int(s["campos"]) / 50), 1), "renunciadas": int(v["renunciadas_vu"]) + int(v["renunciadas_gs"]), "tarde": int(v["tarde"]), "margen_p50_ms": float(re.search(r"margen_ms p50=([\d.-]+)", out)[1]),
                                 "separacion_p99_ms": float(re.search(r"separacion_ms .*?p99=([\d.]+)", out)[1])}
                    filas.append(fila)
                    print(f"{nombre:9} {api:6} x{int(escala) / 4:g} {fps:8} n={a.nucleos}  img/s {fila.get('imagenes_s', 25):5}  renuncia {fila.get('renunciadas', 0):4}  tarde {fila.get('tarde', 0):4}  margen {fila.get('margen_p50_ms', 0):5}  p99 {fila.get('separacion_p99_ms', 0):5}"
                          f"  | juego: tarde {fila['campos_tarde']:3} peor {fila['peor_campo_ms']:6}  sonido: vacios {fila['vacios']} ({fila['silencio_ms']} ms)", flush=True)
    Path(a.salida).write_text(json.dumps(filas, indent=1), encoding="utf-8")


main()
