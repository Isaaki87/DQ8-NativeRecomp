# SPDX-License-Identifier: Apache-2.0
# Copyright (c) 2026 DQ8 Native Recomp contributors
"""Las cinematicas restauradas dentro del juego: el logotipo y el video del titulo, en ventana, con sonido y a tiempo real.

  python tests/integracion_zing_video.py SALIDA.json [--dir CARPETA] [--formato 4:3|16:9] [--solo NOMBRE,...]

Con --formato 16:9, una partida panoramica: el juego tiene que usar las variantes `_W`, y las restauradas mostradas, ser esas y no las otras.

Partida (huella) y sonido tienen que ser identicos a los de la cinematica original en todos los casos. CARPETA conserva las restauradas entre
pasadas; sin ella se generan y se borran (unos dos minutos con una RTX 4080 SUPER)."""
import argparse
import ctypes
import json
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
import integracion_f4 as f4  # noqa: E402
import integracion_f5 as f5  # noqa: E402

# formato: primer campo, ultimo, videos. En 4:3, tarjeta vacia y elegir idioma; en 16:9, una tarjeta con partida panoramica.
FORMATOS = {"4:3": (1270, 2400, "L5_CI_B,TAKA_N"), "16:9": (390, 1500, "L5_CI_W,TAKA_W")}
ZING = f4.RAIZ / "build/bin/alchemy_zing.exe"
CASOS = [  # nombre, opciones, imagenes restauradas distintas que tienen que verse como poco, vacios admitidos
    ("d3d12 1080p", ("--api", "d3d12", "--cinematicas", "1080"), 480),
    ("vulkan 1080p", ("--api", "vulkan", "--cinematicas", "1080"), 480),
    ("d3d11 1080p", ("--api", "d3d11", "--cinematicas", "1080"), 480),
    ("d3d12 1080p x2", ("--api", "d3d12", "--cinematicas", "1080", "--escala", "2"), 480),
    ("d3d12 1080p a 60", ("--api", "d3d12", "--cinematicas", "1080", "--cinematicas-fps", "60"), 750),
    ("d3d12 4K", ("--api", "d3d12", "--cinematicas", "2160"), 480),
    ("Modo PC d3d12 1080p", ("--api", "d3d12", "--cinematicas", "1080", "--modo", "pc", "--fps", "60"), 480),
    ("Modo PC vulkan 1080p a 60", ("--api", "vulkan", "--cinematicas", "1080", "--cinematicas-fps", "60", "--modo", "pc", "--fps", "60"), 750),
    ("Modo PC d3d11 1080p a 30", ("--api", "d3d11", "--cinematicas", "1080", "--modo", "pc", "--fps", "30"), 400),
]
PANORAMICOS = [(f"16:9 {api} {q} a {f}", ("--api", api, "--cinematicas", q, "--cinematicas-fps", f), 750 if f == "60" else 360)
               for api, q, f in (("d3d12", "720", "25"), ("d3d12", "720", "60"), ("d3d12", "1080", "25"), ("d3d12", "1080", "60"), ("d3d12", "2160", "25"), ("d3d12", "2160", "60"),
                                 ("vulkan", "1080", "25"), ("d3d11", "1080", "60"))] + [
    ("16:9 x2", ("--api", "vulkan", "--cinematicas", "1080", "--escala", "2"), 360),
    ("16:9 Modo PC a 60", ("--api", "d3d12", "--cinematicas", "1080", "--cinematicas-fps", "60", "--modo", "pc", "--fps", "60"), 750),
]


def main():
    p = argparse.ArgumentParser()
    p.add_argument("salida"), p.add_argument("--dir"), p.add_argument("--solo", default=""), p.add_argument("--formato", default="4:3", choices=FORMATOS)
    a = p.parse_args()
    DESDE, FIN, VIDEOS = FORMATOS[a.formato]
    ancho = a.formato == "16:9"
    base = Path(tempfile.mkdtemp(prefix="alchemy_video_"))
    cine = Path(a.dir) if a.dir else base / "cine"
    casos, lanzar = [], subprocess.run

    def caso(nombre, bien, detalle=""):
        casos.append({"caso": nombre, "bien": bool(bien), "detalle": detalle})
        print("bien " if bien else "MAL  ", nombre, detalle, flush=True)

    def cuatro(orden, **k):  # cuatro nucleos fisicos
        espera = k.pop("timeout", None)
        k.pop("capture_output", None)
        q = subprocess.Popen(orden, stdout=subprocess.PIPE, stderr=subprocess.PIPE, **k)
        if "--ventana" in orden:
            ctypes.windll.kernel32.SetProcessAffinityMask(ctypes.c_void_p(int(q._handle)), ctypes.c_size_t(0x55))
        out, err = q.communicate(timeout=espera)
        return subprocess.CompletedProcess(orden, q.returncode, out, err)
    try:
        for extra in (("--calidad", "1080"), ("--calidad", "1080", "--fps", "60"), ("--calidad", "2160"), *((("--calidad", "720"), ("--calidad", "720", "--fps", "60"), ("--calidad", "2160", "--fps", "60")) if ancho else ())):
            r = lanzar([ZING, "generar", "--dir", cine, "--solo", VIDEOS, "--perfil", "turbo", *extra], cwd=f4.RAIZ, capture_output=True, text=True, encoding="utf8")
            if r.returncode:
                sys.exit(r.stdout[-300:] + r.stderr)
        (base / "m.pad").write_text("700 16384\n708 0\n900 16384\n908 0\n", newline="\n")
        (base / "s.pad").write_text("700 16384\n708 0\n900 16384\n908 0\n1400 2048\n1408 0\n1430 16384\n1438 0\n1900 2048\n1908 0\n", newline="\n")
        (base / "o/principal").mkdir(parents=True)
        lanzar([str(f4.EXE), "tarjeta", "crear", str(base / "o/principal/tarjeta.ps2")], check=True, capture_output=True)
        if ancho:
            r = f4.jugar(base / "o", "--gs", "hardware", "--inicio", "nueva", "--heroe", "Eva", "--aspecto", "16:9", "--parar", 2100)
            if r["rc"]:
                sys.exit("no se crea la partida panoramica: " + r["err"][-300:])
            (base / "m.pad").write_text("1 0\n", newline="\n")
        r = f4.jugar(base / "o", "--gs", "hardware", "--repetir-mando", base / "m.pad", "--guardar-estado", f"{DESDE}:1", "--parar", DESDE + 3)
        if r["rc"]:
            sys.exit("no se prepara: " + r["err"][-300:])
        f4.subprocess.run = cuatro

        def ver(n, *extra, mando="m.pad", dir=cine):
            shutil.copytree(base / "o", base / n)
            r = f4.jugar(base / n, "--gs", "hardware", "--ventana", "--volumen", "0", "--repetir-mando", base / mando, "--reanudar", "1", "--parar", FIN, "--grabar-audio", base / f"{n}.wav", "--cinematicas-dir", dir, *extra)
            r["d"] = {k: float(v) for k, v in re.findall(r"\b(perdidos|esperas_render|restauradas|sin_version|danadas|recaidas|empieza_ms|tarde|renunciadas|vacios|recortes)=([\d.]+)", r["out"])}
            r["vistas"] = (re.search(r"vistas=(.*?)\s*$", r["out"], re.M) or [0, ""])[1].split()
            r["ms"] = re.search(r"comparar_ms=\S+ componer_ms=\S+ preparar_ms=\S+", r["out"])
            r["son"] = f5.oir(base / f"{n}.wav") if (base / f"{n}.wav").exists() else np.zeros((0, 2))
            shutil.rmtree(base / n)
            return r
        ref = ver("ref", "--api", "d3d12")
        caso("original", ref["rc"] == 0 and "zing=" not in ref["out"] and ref["d"]["vacios"] == 0, f"huella {ref['huella']}")
        # Entre dos pasadas el arranque del sonido puede variar en un bloque: se comparan desde el final.
        def igual(r, con=ref):
            m = min(len(r["son"]), len(con["son"]))
            return r["huella"] == con["huella"] and m > 40 * 960 and abs(len(r["son"]) - len(con["son"])) < 2000 and np.array_equal(r["son"][-m:], con["son"][-m:])
        for i, (nombre, extra, menos) in enumerate(PANORAMICOS if ancho else CASOS):
            if a.solo and nombre not in a.solo.split(","):
                continue
            # La huella incluye la memoria del GS, que a x2 difiere tambien sin ZING: x2 se compara con x2.
            con = ver("ref2", *extra[:2], "--escala", "2") if "--escala" in extra else ref
            r = ver(f"c{i}", *extra)
            d = r["d"]
            bien = r["rc"] == 0 and igual(r, con) and d.get("restauradas", 0) >= menos and (not menos or r["vistas"] == VIDEOS.split(",")) and d.get("danadas", 0) == 0 and d["recaidas"] <= 1 and d["empieza_ms"] < 1500 and d["perdidos"] == 0 and d["vacios"] == 0
            caso(nombre, bien, " ".join(f"{k}={v:.0f}" for k, v in d.items()) + " " + (r["ms"][0] if r["ms"] else "") + " vistas=" + ",".join(r["vistas"]) + ("" if igual(r, con) else f" DISTINTO partida={r['huella'] == con['huella']} muestras={len(r['son'])}/{len(con['son'])}"))
        if ancho and not a.solo:
            # Solo hay restauradas en 4:3: no se estiran ni se recortan para llenar la pantalla; se ve la original panoramica.
            otra = base / "otra"
            for n in ("L5_CI_B", "TAKA_N"):
                if (cine / "1080p" / n).exists():
                    shutil.copytree(cine / "1080p" / n, otra / "1080p" / n)
            if otra.exists():
                r = ver("z", "--api", "d3d12", "--cinematicas", "1080", dir=otra)
                caso("16:9 con solo las 4:3 restauradas: la original", r["rc"] == 0 and igual(r) and r["d"]["restauradas"] == 0 and not r["vistas"])
        elif not a.solo:
            # Saltar los videos con el mando: el juego sigue igual y la restaurada desaparece con el.
            s0, s1 = ver("s0", "--api", "d3d12", mando="s.pad"), ver("s1", "--api", "d3d12", "--cinematicas", "1080", mando="s.pad")
            caso("saltar las cinematicas", s1["rc"] == 0 and igual(s1, s0) and s1["d"]["perdidos"] == 0 and s1["d"]["vacios"] == 0, f"huella {s1['huella']}, sin saltar {ref['huella']}, restauradas={s1['d']['restauradas']:.0f}")
            # Un bloque danado y otro que falta: ahi se ve la original y nada mas cambia.
            roto = base / "roto"
            shutil.copytree(cine / "1080p", roto / "1080p")
            b = roto / "1080p/TAKA_N/000050.mp4"
            datos = bytearray(b.read_bytes())
            datos[len(datos) // 2] ^= 1
            b.write_bytes(datos)
            (roto / "1080p/TAKA_N/000150.mp4").unlink()
            r = ver("r", "--api", "d3d12", "--cinematicas", "1080", dir=roto)
            caso("un bloque danado y otro que falta", r["rc"] == 0 and igual(r) and r["d"]["danadas"] == 2 and r["d"]["restauradas"] > 350 and r["d"]["perdidos"] == 0, f"restauradas={r['d']['restauradas']:.0f} danadas={r['d']['danadas']:.0f}")
            r = ver("n", "--api", "d3d12", "--cinematicas", "1080", dir=base / "nada")
            caso("sin restauradas, la original", r["rc"] == 0 and igual(r) and r["d"]["restauradas"] == 0)
    finally:
        shutil.rmtree(base, ignore_errors=True)
    mal = sum(not c["bien"] for c in casos)
    print(f"{len(casos) - mal} de {len(casos)}")
    Path(a.salida).write_text(json.dumps(casos, indent=1, ensure_ascii=False) + "\n", encoding="utf8")
    return mal


if __name__ == "__main__":
    sys.exit(main())
