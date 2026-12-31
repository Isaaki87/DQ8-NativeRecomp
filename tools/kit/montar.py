#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Prepara el producto: el programa ya compilado y kit/, con todo lo que Alchemy Builder necesita para recompilar la aventura en un Windows
sin herramientas de desarrollo. No lleva nada del juego. Lo llama el destino `producto` de CMake (docs/COMPILAR.md).

    python tools/kit/montar.py --bin build/producto/bin --llvm "C:/Program Files/LLVM" --modulo ID --vc CARPETA --salida DIR [--recursos-locales]"""
import argparse
import hashlib
import json
import re
import os
import shutil
import sys
import zipfile
from pathlib import Path

RAIZ = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(RAIZ / "tools" / "recon"))
RUNTIME = RAIZ / "external/ps2rt/runtime/include/ps2"
# Datos del programa que el código traducido toca directamente: en la biblioteca se leen a través de su ranura.
DATOS = {"memory.hpp": ["extern std::uint8_t g_ram[];", "extern std::uint8_t g_spr[];", "extern bool g_watch_on;", "extern std::uint32_t g_watch_base, g_watch_end;"],
         "hooks.hpp": ["extern Hooks g_hooks;"]}


def escribe(p, texto):
    p.parent.mkdir(parents=True, exist_ok=True)
    p.write_text(texto, encoding="utf-8", newline="\n")


def copia(de, a):
    a.parent.mkdir(parents=True, exist_ok=True)
    a.unlink(missing_ok=True)  # si es un enlace, escribir encima cambiaría el original
    if de.stat().st_size < 1 << 20:  # lo que se edita a mano, siempre aparte: con un enlace, cambiaría solo en un producto ya montado
        shutil.copyfile(de, a)
        return
    try:
        os.link(de, a)  # en el mismo disco no ocupa dos veces
    except OSError:
        shutil.copyfile(de, a)


def cabecera(de, a):
    s = de.read_text(encoding="utf-8")
    for linea in DATOS.get(de.name, []):
        if s.count(linea) != 1:
            sys.exit(f"{de.name} ya no declara: {linea}")
        s = s.replace(linea, linea.replace("extern ", "extern __declspec(dllimport) "))
    escribe(a, s)


def kit(k, llvm, bin_, modulo):
    copia(llvm / "bin/clang.exe", k / "clang/bin/clang.exe")
    copia(llvm / "bin/lld-link.exe", k / "clang/bin/lld-link.exe")
    # De las cabeceras de Clang, solo las que se usan: los intrínsecos de x86.
    recursos = max((llvm / "lib/clang").iterdir(), key=lambda p: int(re.sub(r"\D", "", p.name) or 0)) / "include"
    for f in recursos.glob("*.h"):
        if re.search(r"intrin|mm_|cpuid|x86|adx|bmi|^__std|^std|^float|^limits|^iso646", f.name):
            copia(f, k / "clang/include" / f.name)
    for f in ("eerecomp.exe", "vurecomp.exe"):
        copia(bin_ / f, k / "bin" / f)
    for f in RUNTIME.glob("*.hpp"):
        cabecera(f, k / "include/ps2" / f.name)
    for f in (RAIZ / "src/ee/kit/estandar").iterdir():
        copia(f, k / "estandar" / f.name)
    cabecera(RAIZ / "src/whack/hooks.hpp", k / "include/whack/hooks.hpp")
    copia(RAIZ / "src/whack/pal.hpp", k / "include/whack/pal.hpp")
    for f in ("module.hpp", "enlaces.inc"):
        copia(RAIZ / "src/ee" / f, k / "include/ee" / f)
    copia(RAIZ / "src/ee/kit/modulo.cpp", k / "fuente/modulo.cpp")
    copia(RAIZ / "src/ee/kit/vu1_rapido.hpp", k / "include/ee/vu1_rapido.hpp")
    copia(RAIZ / "src/whack/ee_hooks.cpp", k / "fuente/ee_hooks.cpp")
    copia(RAIZ / "tools/nativo/vu1_receta.txt", k / "vu1_receta.txt")
    r = json.loads((RAIZ / "reports/reconocimiento_pal.json").read_text(encoding="utf-8"))
    piezas = [("SLES_539.74", r["elf"]["sha256"], "SLES_539.74.elf")]
    piezas += [(o["fichero"].lstrip("/"), o["sha256"], f"overlays/{int(o['carga'], 16):x}_{Path(o['fichero']).stem}.bin") for o in r["overlays"]]
    escribe(k / "disco.txt", "".join(" ".join(p) + "\n" for p in piezas))
    escribe(k / "id.txt", modulo)
    ficheros = sorted((p for p in k.rglob("*") if p.is_file() and p.name != "kit.txt"), key=lambda p: p.relative_to(k).as_posix())
    escribe(k / "kit.txt", "".join(f"{hashlib.sha256(p.read_bytes()).hexdigest()} {p.stat().st_size} {p.relative_to(k).as_posix()}\n" for p in ficheros))


def zing(s, bin_, vc):
    copia(bin_ / "alchemy_zing.exe", s / "alchemy_zing.exe")
    for f in ("external/zing/restaurar.onnx", "external/zing/intermedia.onnx", "external/onnxruntime/bin/onnxruntime.dll", "external/onnxruntime/bin/DirectML.dll"):
        copia(RAIZ / f, s / "zing" / Path(f).name)
    # ONNX Runtime usa el runtime de Visual C++, que un Windows limpio no trae. Va a su lado, sin instalar nada.
    for f in ("msvcp140.dll", "msvcp140_1.dll", "vcruntime140.dll", "vcruntime140_1.dll"):
        copia(vc / f, s / "zing" / f)


# La de Windows Kits/10/Redist/D3D/x64 del SDK 10.0.26100: la que Microsoft deja redistribuir. Otra versión se revisa antes de cambiar la huella.
DXC = "b855ee494c60a5dd0638d4574bc4d728c87fac5d415b9be3122058b5adefda77"


def dxc(s, carpeta, paquete):
    """Direct3D 12: sus sombreadores ya compilados (dxil.pack) y el compilador, para los estados que no estén en el paquete."""
    for f in ("dxcompiler.dll", "dxil.pack", "licencias/DXC.txt"):
        (s / f).unlink(missing_ok=True)
    if carpeta:
        if hashlib.sha256((carpeta / "dxcompiler.dll").read_bytes()).hexdigest() != DXC:
            sys.exit(f"{carpeta / 'dxcompiler.dll'} no es la versión revisada")
        shutil.copyfile(carpeta / "dxcompiler.dll", s / "dxcompiler.dll")
        copia(RAIZ / "tools/kit/licencias/DXC.txt", s / "licencias/DXC.txt")
    if paquete:
        shutil.copyfile(paquete, s / "dxil.pack")  # sin enlace: se reescribe en su sitio


def licencias(s):
    e = RAIZ / "external"
    for de, a in ((e / "irongs/LICENSE", "IronGS.txt"), (e / "irongs/NOTICE", "IronGS-NOTICE.txt"), (e / "ps2rt/LICENSE", "ps2rt.txt"), (e / "ps2rt/runtime/src/ipu/NOTICE", "ps2rt-IPU.txt"),
                  (e / "charis-sil/OFL.txt", "CharisSIL-OFL.txt"), (e / "onnxruntime/LICENSE", "ONNXRuntime.txt"), (e / "onnxruntime/ThirdPartyNotices.txt", "ONNXRuntime-terceros.txt"),
                  (e / "onnxruntime/LICENSE.DirectML.txt", "DirectML.txt"), (e / "zing/LICENSE.AnimeSR.txt", "AnimeSR.txt"), (e / "zing/LICENSE.RIFE.txt", "RIFE.txt")):
        copia(de, s / "licencias" / a)
    apache = (e / "irongs/LICENSE").read_text(encoding="utf-8")
    if "Apache License" not in apache[:400]:
        sys.exit("external/irongs/LICENSE ya no es la Apache 2.0")
    escribe(s / "licencias/Apache-2.0.txt", apache)
    for f in ("LLVM.txt", "LLVM-LICENSE.txt", "VisualCpp.txt"):
        copia(RAIZ / "tools/kit/licencias" / f, s / "licencias" / f)


# Lo único que puede ir en el paquete que se publica. Lo demás (partidas, ajustes, aventura) no sale del equipo.
PUBLICO = {"DQ8 Native Recomp.exe", "dxcompiler.dll", "dxil.pack", "alchemy_zing.exe", "recomplauncher.json", "README.md", "LEEME.md", "CHANGELOG.md", "LICENSE", "NOTICE", "ISO", "external", "kit", "licencias", "temas", "zing"}
# Logotipo, mapa e icono: solo con --recursos-locales, por orden del propietario (D51 en la v0.0.1, D66 en la v0.0.2), y solo estos ficheros exactos.
IDENTIDAD = {"logo.png": "cf69b984cc224a9bce652f06dc39d121ffebcbecb308398c08e03546f9e47904", "fondo.png": "09dbb1ea22cce26e59b18e4ded2c3ce61c62e6a497d10085b210bd05ee4bcec3",
             "icono.png": "71cc97d53740ac5ea2204564fd965ba2a62de23d13e1a58e6b264f0647f72ae9", "icono.ico": "7fd9dd1665e40106f4aa284f9421acf32cf454be5c7242b383cdcdae6dc999e9"}


def empaqueta(s, destino, icono_oficial, identidad):
    if identidad and {p.name: hashlib.sha256(p.read_bytes()).hexdigest() for p in (s / "recursos").iterdir()} != IDENTIDAD:
        sys.exit("no se empaqueta: recursos/ no es exactamente la identidad visual aprobada")
    sobra = sorted(p.name for p in s.iterdir() if p.name not in PUBLICO | ({"recursos"} if identidad else set()))
    if sobra:
        sys.exit(f"no se empaqueta: en {s} hay cosas que no se publican: {', '.join(sobra)}")
    ficheros = sorted((p for p in s.rglob("*") if p.is_file()), key=lambda p: p.relative_to(s).as_posix())
    propios = (s / "DQ8 Native Recomp.exe").read_bytes()
    if icono_oficial.is_file() and (icono_oficial.read_bytes()[-20000:-1000] in propios) != identidad:
        sys.exit("no se empaqueta: el icono del ejecutable no corresponde. Configura ALCHEMY_RECURSOS_LOCALES igual que --recursos-locales")
    for p in ficheros:
        if p.suffix.lower() in {".iso", ".elf", ".ps2", ".psu", ".alcsave", ".zing", ".mvi", ".mwv", ".log", ".map", ".pdb"}:
            sys.exit(f"no se empaqueta: {p}")
        datos = p.read_bytes()
        for ruta in {str(RAIZ), RAIZ.as_posix(), str(Path.home()), Path.home().as_posix()}:
            if ruta.encode() in datos or ruta.encode("utf-16-le") in datos:
                sys.exit(f"no se empaqueta: {p.name} contiene una ruta de este equipo")
    destino.parent.mkdir(parents=True, exist_ok=True)
    # En la raíz del ZIP y con fecha fija: así lo espera el actualizador, y el mismo contenido da siempre la misma huella.
    with zipfile.ZipFile(destino, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        for p in ficheros:
            i = zipfile.ZipInfo(p.relative_to(s).as_posix(), (2026, 12, 28, 0, 0, 0))
            i.compress_type, i.external_attr = zipfile.ZIP_DEFLATED, 0o644 << 16
            z.writestr(i, p.read_bytes(), compresslevel=9)
    h = hashlib.sha256(destino.read_bytes()).hexdigest()
    escribe(destino.with_name(destino.name + ".sha256"), f"{h} *{destino.name}\n")
    print(f"{destino}: {len(ficheros)} ficheros, {destino.stat().st_size / 1e6:.1f} MB, sha256 {h}")


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--bin", type=Path, required=True)
    p.add_argument("--llvm", type=Path, required=True)
    p.add_argument("--modulo", required=True)
    p.add_argument("--salida", type=Path, required=True)
    p.add_argument("--vc", type=Path, required=True, help="carpeta Microsoft.VC143.CRT de los redistribuibles de Visual C++")
    p.add_argument("--dxc", type=Path, help="carpeta Redist/D3D/x64 del SDK de Windows: incluye el compilador de Direct3D 12")
    p.add_argument("--dxil", type=Path, help="sombreadores de Direct3D 12 ya compilados: alchemy_lab --dxil")
    p.add_argument("--recursos-locales", action="store_true", help="copia recursos/ (logotipo, mapa e icono). Con --zip también se distribuyen: solo con orden del propietario")
    p.add_argument("--zip", type=Path, help="además, el paquete para publicar y su huella")
    a = p.parse_args()
    s = a.salida
    # Se rehace solo lo que es del producto: las partidas, la configuración y la aventura ya compilada no se tocan.
    for d in ("kit", "temas", "licencias", "recursos", "zing", "external"):
        if (s / d).is_dir():
            shutil.rmtree(s / d)
    s.mkdir(parents=True, exist_ok=True)
    copia(a.bin / "DQ8 Native Recomp.exe", s / "DQ8 Native Recomp.exe")
    shutil.copytree(RAIZ / "temas", s / "temas")
    if a.recursos_locales and (RAIZ / "recursos").is_dir():
        shutil.copytree(RAIZ / "recursos", s / "recursos")
    copia(RAIZ / "external/charis-sil/CharisSIL-Regular.ttf", s / "external/charis-sil/CharisSIL-Regular.ttf")
    for f in ("recomplauncher.json", "README.md", "LEEME.md", "CHANGELOG.md", "LICENSE", "NOTICE"):
        copia(RAIZ / f, s / f)
    if not (s / "ISO/LEEME.txt").exists():
        escribe(s / "ISO/LEEME.txt", "Put your own Dragon Quest VIII ISO here (European PAL edition, SLES-53974).\nPon aquí tu ISO de Dragon Quest VIII (edición europea PAL, SLES-53974).\n")
    zing(s, a.bin, a.vc)
    licencias(s)
    dxc(s, a.dxc, a.dxil)
    kit(s / "kit", a.llvm, a.bin, a.modulo)
    total = sum(f.stat().st_size for d in ("kit", "zing", "temas") for f in (s / d).rglob("*") if f.is_file())
    print(f"producto en {s}: {total / 1e6:.0f} MB")
    if a.zip:
        empaqueta(s, a.zip, RAIZ / "recursos/icono.ico", a.recursos_locales)


if __name__ == "__main__":
    main()
