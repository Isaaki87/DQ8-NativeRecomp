# SPDX-License-Identifier: Apache-2.0
# Copyright (c) 2026 DQ8 Native Recomp contributors
"""Trae las dos bibliotecas que usa el generador de ZING y comprueba sus huellas. Para jugar o importar un paquete no hacen falta.

  python tools/zing/preparar.py            las descarga de nuget.org a external/onnxruntime/bin
  python tools/zing/preparar.py --comprobar   solo mira si estan y son las buenas
"""
import hashlib
import io
import sys
import urllib.request
import zipfile
from pathlib import Path

BASE = Path(__file__).resolve().parents[2] / "external/onnxruntime/bin"
PIEZAS = {  # fichero: paquete, version, ruta dentro, SHA-256
    "onnxruntime.dll": ("microsoft.ml.onnxruntime.directml", "1.24.4", "runtimes/win-x64/native/onnxruntime.dll", "e7eedec6a6f26dc39dc948276a75ef6d2bee3fff944d874ceed0bbd3b97bff40"),
    "DirectML.dll": ("microsoft.ai.directml", "1.15.4", "bin/x64-win/DirectML.dll", "9c9e6d822561c6c41b90e6994b3e8857cf1d66dbfb1e0c4c799c7c89b4e92da1"),
}


def huella(datos):
    return hashlib.sha256(datos).hexdigest()


def main():
    BASE.mkdir(parents=True, exist_ok=True)
    mal = 0
    for nombre, (paquete, version, dentro, sha) in PIEZAS.items():
        destino = BASE / nombre
        if destino.exists() and huella(destino.read_bytes()) == sha:
            print("bien ", nombre)
            continue
        if "--comprobar" in sys.argv:
            print("FALTA", nombre)
            mal += 1
            continue
        url = f"https://www.nuget.org/api/v2/package/{paquete}/{version}"
        print("bajo ", url)
        with urllib.request.urlopen(urllib.request.Request(url, headers={"User-Agent": "zing"}), timeout=120) as r:
            datos = zipfile.ZipFile(io.BytesIO(r.read())).read(dentro)
        if huella(datos) != sha:
            print("ERROR", nombre, "no es el esperado: no se guarda")
            mal += 1
            continue
        destino.write_bytes(datos)
        print("bien ", nombre)
    return mal


sys.exit(main())
