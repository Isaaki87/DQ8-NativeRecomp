# SPDX-License-Identifier: Apache-2.0
# Copyright (c) 2026 DQ8 Native Recomp contributors
"""A/B de ZING con el juego en marcha: la misma escena con y sin generacion en segundo plano, en ventana, con sonido y a tiempo real.

  python tests/integracion_zing_juego.py SALIDA.json [--nucleos 4] [--segundos 12] [--modos original,pc] [--fondo no,eco,turbo] [--api d3d12] [--calidad 1080]

De uno en uno y sin nada mas abierto. Partida y sonido tienen que ser identicos en todas las pasadas."""
import argparse
import ctypes
import json
import re
import shutil
import subprocess
import sys
import tempfile
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools/zing"))
import integracion_f4 as f4  # noqa: E402
import integracion_f5 as f5  # noqa: E402
from integracion_modos import DIBUJO  # noqa: E402

GUARDA = 6200


def main():
    p = argparse.ArgumentParser()
    p.add_argument("salida")
    p.add_argument("--nucleos", type=int, default=4), p.add_argument("--segundos", type=int, default=12), p.add_argument("--modos", default="original,pc")
    p.add_argument("--fondo", default="no,eco,turbo"), p.add_argument("--api", default="d3d12"), p.add_argument("--calidad", default="1080"), p.add_argument("--huellas", action="store_true")
    a = p.parse_args()
    base, cine = Path(tempfile.mkdtemp(prefix="alchemy_zing_")), f4.RAIZ / "build/zing_juego"
    shutil.rmtree(cine, ignore_errors=True)
    filas, nucleos = [], sum(1 << 2 * i for i in range(a.nucleos))
    lanzar = subprocess.run

    def limitado(orden, **k):  # el generador hereda los mismos nucleos que el juego
        espera = k.pop("timeout", None)
        k.pop("capture_output", None)
        q = subprocess.Popen(orden, stdout=subprocess.PIPE, stderr=subprocess.PIPE, **k)
        if "--ventana" in orden and a.nucleos:
            ctypes.windll.kernel32.SetProcessAffinityMask(ctypes.c_void_p(int(q._handle)), ctypes.c_size_t(nucleos))
        out, err = q.communicate(timeout=espera)
        return subprocess.CompletedProcess(orden, q.returncode, out, err)
    try:
        f4.jugar(base / "a", "--gs", "hardware", "--inicio", "nueva", "--heroe", "Ocho", "--grabar-mando", base / "a.pad", "--parar-tras-menus")
        L = (base / "a.pad").read_text().split("\n")[:-1]
        fin = GUARDA + a.segundos * 50
        for v in range(int(L[-1].split()[0]) + 200, fin, 100):
            L += [f"{v} 16384", f"{v + 8} 0"]
        (base / "b.pad").write_text("\n".join(L) + "\n", newline="\n")
        (base / "o/principal").mkdir(parents=True)
        lanzar([str(f4.EXE), "tarjeta", "crear", str(base / "o/principal/tarjeta.ps2")], check=True, capture_output=True)
        r = f4.jugar(base / "o", "--repetir-mando", base / "b.pad", "--gs", "hardware", "--guardar-estado", f"{GUARDA}:1", "--parar", GUARDA + 3)
        if r["rc"]:
            sys.exit("no se prepara la escena: " + r["err"][-300:])
        f4.subprocess.run = limitado
        ref = None
        for modo in a.modos.split(","):
            for fondo in a.fondo.split(","):
                n = f"{modo}_{fondo}"
                shutil.copytree(base / "o", base / n)
                try:
                    from medir import Vatios
                    w = Vatios()
                except Exception:
                    w = None
                t = time.time()
                extra = ("--modo", "pc", "--fps", "60") if modo == "pc" else ()
                h = ("--huellas", f"100:{base / n}.h") if a.huellas else ()
                r = f4.jugar(base / n, "--gs", "hardware", "--api", a.api, "--ventana", "--volumen", "0", "--repetir-mando", base / "b.pad", "--reanudar", "1", "--parar", fin, "--grabar-audio", base / "g.wav", "--cinematicas", a.calidad,
                             "--cinematicas-dir", cine, "--cinematicas-fondo", fondo, *extra, *h)
                v = w.entre(t + 3, time.time() - 1) if w else []
                if w:
                    w.p.kill()
                time.sleep(1.5)  # el generador nota el cierre y guarda
                abierto = "alchemy_zing" in lanzar(["tasklist"], capture_output=True, text=True, errors="replace").stdout
                g = f5.oir(base / "g.wav")
                ref = g if ref is None else ref
                m = min(len(ref), len(g))
                d = {k: float(x) for k, x in re.findall(r"\b(perdidos|esperas_render|tarde|renunciadas|presentadas|vacios|recortes)=([\d.]+)", r["out"])}
                log = (cine / "fondo.log").read_text(encoding="utf8", errors="replace") if fondo != "no" and (cine / "fondo.log").exists() else ""
                fin_g = re.search(r"resultado=(.*?) dispositivo.*hechas=(\d+).*pausas=(\d+) segundos=([\d.]+) inferencia=([\d.]+)", log)
                fila = {"modo": modo, "fondo": fondo, "rc": r["rc"], **d, "mismo_sonido": m > 0 and abs(len(ref) - len(g)) < 2000 and bool((ref[-m:] == g[-m:]).all()), "vatios": round(sum(x[1] for x in v) / len(v), 1) if v else None,
                        "gpu_c": max((x[2] for x in v), default=None), "generadas": int(fin_g[2]) if fin_g else 0, "pausas": int(fin_g[3]) if fin_g else 0, "generador": fin_g[1] if fin_g else "", "sigue_abierto": abierto}
                if a.huellas:
                    fila["huellas"] = f4.huellas(Path(f"{base / n}.h"), DIBUJO + ("vu",))
                filas.append(fila)
                print({k: v for k, v in fila.items() if k != "huellas"}, flush=True)
                if r["rc"]:
                    print(r["out"][-600:], r["err"][-600:])
        if a.huellas:
            iguales = all(f["huellas"] == filas[0]["huellas"] and f["huellas"] for f in filas)
            print("misma partida:", iguales, len(filas[0]["huellas"]))
            for f in filas:
                f.pop("huellas")
            filas.append({"misma_partida": iguales})
    finally:
        shutil.rmtree(base, ignore_errors=True)
        shutil.rmtree(cine, ignore_errors=True)
    Path(a.salida).write_text(json.dumps({"nucleos": a.nucleos, "segundos": a.segundos, "api": a.api, "calidad": a.calidad, "pasadas": filas}, indent=1) + "\n", encoding="utf8")


if __name__ == "__main__":
    main()
