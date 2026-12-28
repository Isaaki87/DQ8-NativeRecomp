"""Resume lo que alchemy_m1b --auditoria escribe: llamadas a la API por campo, por escena y ruta.

    python tools/m1b/auditoria.py [--json SALIDA] CARPETA

Los ficheros se llaman ESCENA.API.RUTA.jsonl. Se descartan los cuatro primeros campos: crean destinos, texturas y shaders.
La media cuenta todos los campos; el juego dibuja en uno de cada dos, asi que un cuadro cuesta el doble. Los maximos son de un campo.
El tiempo de GPU va de la primera a la ultima orden de cada envio: incluye los huecos si la CPU no la alimenta.
"""
import json
import pathlib
import sys

CALLS = ["draws", "dispatches", "barreras", "copias", "limpiezas", "mapeos", "pipelines", "enlaces", "constantes", "tijeras", "ventanas",
         "destinos", "envios"]
OWN = ["lotes", "lecturas", "pixeles_leidos", "vaciados_de_cola", "rellenos_compute", "copias_de_si_mismo", "especializados",
       "por_adjuntos", "descodificaciones", "descodificaciones_sobre_destino"]
TIMES = {"ms": 1, "gpu_ns": 1e6, "espera_ns": 1e6}
SKIP = 4


def summary(path):
    rows = [json.loads(line) for line in path.read_text().splitlines()][SKIP:]
    out = {"campos": len(rows)}
    for key in CALLS + OWN:
        values = [r[key] for r in rows]
        out[key] = {"media": round(sum(values) / len(values), 2), "max": max(values)}
    for key, unit in TIMES.items():
        values = sorted(r[key] / unit for r in rows if r["draws"])
        out[key.replace("_ns", "_ms")] = ({"p50": round(values[len(values) // 2], 2), "max": round(values[-1], 2)} if values else None)
    return out


def main():
    args = sys.argv[1:]
    target = args.pop(0) and args.pop(0) if args[:1] == ["--json"] else None
    result = {}
    for path in sorted(pathlib.Path(args[0]).glob("*.jsonl")):
        scene, api, route = path.stem.split(".")
        result.setdefault(scene, {})[f"{api}.{route}"] = summary(path)
    shown = ["draws", "dispatches", "barreras", "copias", "pipelines", "enlaces", "constantes", "tijeras", "destinos", "envios", "lecturas"]
    for scene, routes in result.items():
        print(f"\n{scene}\n{'':22}" + "".join(k[:9].rjust(10) for k in shown) + "  gpu p50/max   cpu p50")
        for route, r in routes.items():
            gpu, cpu = r["gpu_ms"] or {"p50": 0, "max": 0}, r["ms"] or {"p50": 0}
            print(f"{route:22}" + "".join(f"{r[k]['media']:10.1f}" for k in shown) + f"  {gpu['p50']:5.1f}/{gpu['max']:5.1f} {cpu['p50']:8.1f}")
    if target:
        pathlib.Path(target).write_text(json.dumps(result, indent=1, ensure_ascii=False), encoding="utf-8")


if __name__ == "__main__":
    main()
