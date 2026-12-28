"""Pasa la matriz de M1b (docs/PRUEBA_M1B.md) exigiendo cero diferencias y junta los resultados.

    python tools/m1b/matriz.py SALIDA.json [--rapida] [--hilos 3]

--rapida: las ocho trazas en las tres API con orden por pixel. Sin ella, los 20 ejes de F5. Devuelve 1 si algo difiere o falta.
"""
import argparse, glob, json, os, subprocess, sys, tempfile
from concurrent.futures import ThreadPoolExecutor

RAIZ = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
EXE = os.path.join(RAIZ, "build", "bin", "alchemy_m1b.exe")
WARP = ["--adaptador", "Microsoft Basic Render Driver"]


def ejes(rapida):
    salida = {}
    for api in ("vulkan", "d3d12", "d3d11"):
        salida[api] = (["--api", api], True, {})
        if rapida:
            continue
        salida[api + "_sin"] = (["--api", api, "--sin-orden"], True, {})
        salida[api + "_general"] = (["--api", api, "--sin-especializar"], True, {})
        salida["sint_" + api] = (["--api", api], False, {})
        salida["sint_" + api + "_sin"] = (["--api", api, "--sin-orden"], False, {})
        if api != "vulkan":
            salida["warp_" + api] = (["--api", api] + WARP, True, {})
            salida["sint_warp_" + api] = (["--api", api] + WARP, False, {})
    if not rapida:
        salida["d3d11_nivel11_0"] = (["--api", "d3d11"], True, {"COREGS_HW_D3D11_LEVEL": "11_0"})
    return salida


def main():
    p = argparse.ArgumentParser()
    p.add_argument("salida")
    p.add_argument("--rapida", action="store_true")
    p.add_argument("--hilos", type=int, default=3)
    a = p.parse_args()
    trazas = sorted(glob.glob(os.path.join(RAIZ, "cache", "m0", "*.gs")))
    if not trazas:
        sys.exit("No hay trazas en cache/m0")
    trabajos = []
    for eje, (opciones, con_trazas, entorno) in ejes(a.rapida).items():
        for traza in trazas if con_trazas else [None]:
            trabajos.append((eje, opciones, traza, entorno))
    with tempfile.TemporaryDirectory() as tmp:
        def correr(par):
            i, (eje, opciones, traza, entorno) = par
            f = os.path.join(tmp, f"{i}.json")
            orden = [EXE, *opciones, "--exigir-iguales", "--json", f] + (["--traza", traza] if traza else [])
            r = subprocess.run(orden, cwd=RAIZ, env={**os.environ, **entorno}, capture_output=True, text=True, errors="replace")
            return eje, traza, r.returncode, json.load(open(f, encoding="utf-8")) if os.path.exists(f) else None, r.stderr[-300:]
        with ThreadPoolExecutor(a.hilos) as grupo:
            hechos = list(grupo.map(correr, enumerate(trabajos)))
    junto, malos = {}, 0
    for eje, traza, codigo, datos, error in hechos:
        nombre = f"{eje} {os.path.basename(traza) if traza else 'sinteticos'}"
        if codigo or datos is None:
            malos += 1
            print("FALLA", nombre, codigo, error.strip())
        if datos is None:
            continue
        if eje in junto:
            junto[eje]["casos"] += datos["casos"]
        else:
            junto[eje] = datos
    json.dump(junto, open(a.salida, "w", encoding="utf-8", newline="\n"), ensure_ascii=False, indent=1)
    distintos = sum(c["campos_distintos"] for d in junto.values() for c in d["casos"])
    print(f"{len(junto)} ejes, {sum(len(d['casos']) for d in junto.values())} casos, {distintos} campos distintos, {malos} fallos")
    return 1 if malos or distintos else 0


if __name__ == "__main__":
    sys.exit(main())
