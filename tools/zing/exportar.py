# SPDX-License-Identifier: Apache-2.0
# Copyright (c) 2026 DQ8 Native Recomp contributors
"""Convierte los pesos publicados a los dos modelos ONNX de ZING. Solo hace falta para rehacerlos: el usuario no necesita PyTorch.

  python tools/zing/exportar.py CARPETA_DE_PRUEBAS SALIDA     (cache/zing: pesos en w/ y motion/; docs/ZING.md dice de donde salen)

restaurar.onnx  AnimeSR v2 (Tencent, Apache-2.0): tres imagenes seguidas y un estado -> imagen restaurada al tamano pedido y estado nuevo
intermedia.onnx RIFE 4.26 (hzwer, MIT): dos imagenes y un instante entre 0 y 1 -> la imagen de ese instante
Los dos toman y dan bytes RGB. Por dentro usan media precision, con los mismos operadores en DirectML, CUDA y CPU.
"""
import importlib.util
import sys
from pathlib import Path

import numpy as np
import onnx
import torch
import torch.nn as nn
import torch.nn.functional as F

W, H, S = 512, 448, 4


def pesos(red, ruta, clave=None):
    d = torch.load(ruta, map_location="cpu", weights_only=True)
    d = d[clave] if clave and clave in d else d
    falta = red.load_state_dict({k.replace("module.", ""): v for k, v in d.items()}, strict=False).missing_keys
    assert not falta, falta[:3]
    return red.eval()


class Restaurar(nn.Module):
    """La celda de AnimeSR, y despues lo que no es del modelo: devolver el tono medio al original y llevar a la salida con Lanczos."""

    def __init__(self, red):
        super().__init__()
        self.celda = red.recurrent_cell
        g = torch.exp(-((torch.arange(25.0) - 12) ** 2) / (2 * 6.0**2))
        self.register_buffer("gv", (g / g.sum()).view(1, 1, 25, 1).repeat(3, 1, 1, 1))
        self.register_buffer("gh", (g / g.sum()).view(1, 1, 1, 25).repeat(3, 1, 1, 1))

    def borroso(self, x):
        n = F.conv2d(F.conv2d(torch.ones_like(x), self.gv, padding=(12, 0), groups=3), self.gh, padding=(0, 12), groups=3)
        return F.conv2d(F.conv2d(x, self.gv, padding=(12, 0), groups=3), self.gh, padding=(0, 12), groups=3) / n

    def forward(self, imagenes, estado, filas, columnas):
        x = imagenes.permute(0, 3, 1, 2).to(self.gv.dtype) / 255
        ahora = x[:, 3:6]
        o = self.celda(torch.cat((x, estado), 1))
        grande = F.pixel_shuffle(o[:, :48], S) + F.interpolate(ahora, scale_factor=S, mode="bilinear", align_corners=False)
        sigue = torch.cat((F.pixel_unshuffle(grande, S), F.leaky_relu(o[:, 48:], 0.1)), 1)
        # AnimeSR oscurece y satura un poco: se le suma la diferencia de tono, muy borrosa para no traer de vuelta el ruido del MPEG-2.
        grande = grande + F.interpolate(self.borroso(ahora - F.avg_pool2d(grande, S)), scale_factor=S, mode="bilinear", align_corners=False)
        salida = torch.matmul(torch.matmul(filas, grande), columnas)
        return (salida.clamp(0, 1) * 255 + 0.5).to(torch.uint8).permute(0, 2, 3, 1), sigue


class Intermedia(nn.Module):
    """RIFE con la rejilla como entrada: asi un solo archivo vale para todos los tamanos (multiplos de 64)."""

    def __init__(self, red, modulo):
        super().__init__()
        self.red, self.modulo = red, modulo

    def forward(self, antes, despues, instante, rejilla, paso):
        def desplaza(x, flujo):  # el «warp» de RIFE, en 32 bits: con 16 no distingue medio pixel
            g = (rejilla + flujo.float() * paso).permute(0, 2, 3, 1)
            return F.grid_sample(x.float(), g, mode="bilinear", padding_mode="border", align_corners=True).to(x.dtype)
        self.modulo.warp = desplaza
        t = self.red.encode.cnn0.weight.dtype
        a, b = (z.permute(0, 3, 1, 2).to(t) / 255 for z in (antes, despues))
        o = self.red(torch.cat((a, b), 1), instante, [16, 8, 4, 2, 1])[2][-1]
        return (o.clamp(0, 1) * 255 + 0.5).to(torch.uint8).permute(0, 2, 3, 1)


def modulo(nombre, ruta):
    s = importlib.util.spec_from_file_location(nombre, ruta)
    m = importlib.util.module_from_spec(s)
    s.loader.exec_module(m)
    return m


def main():
    base, salida = Path(sys.argv[1]).resolve(), Path(sys.argv[2])
    salida.mkdir(parents=True, exist_ok=True)
    torch.set_grad_enabled(False)
    sys.path.insert(0, str(base / "py"))
    import modelos
    red = Restaurar(modelos.FUERA["animesr"][0]()).eval().half()
    entrada = (torch.zeros(1, H, W, 9, dtype=torch.uint8), torch.zeros(1, 112, H, W).half(), torch.zeros(1080, H * S).half(), torch.zeros(W * S, 1920).half())
    torch.onnx.export(red.cuda(), tuple(e.cuda() for e in entrada), str(salida / "restaurar.onnx"), opset_version=17, input_names=["imagenes", "estado", "filas", "columnas"], output_names=["salida", "estado_nuevo"],
                      dynamic_axes={"filas": {0: "alto"}, "columnas": {1: "ancho"}, "salida": {1: "alto", 2: "ancho"}})
    fuente = next((base / "motion/rife426").rglob("IFNet_HDv3.py"))
    sys.path.insert(0, str(next((base / "motion/gmfss").glob("GMFSS*"))))
    m = modulo("rife", fuente)
    rife = Intermedia(pesos(m.IFNet(), fuente.parent / "flownet.pkl").half(), m).eval().cuda()
    w, h = 512, 448
    z = torch.zeros(1, h, w, 3, dtype=torch.uint8)
    rejilla = torch.stack(torch.meshgrid(torch.linspace(-1, 1, w), torch.linspace(-1, 1, h), indexing="xy"))[None]
    entrada = (z, z, torch.full((1, 1, 1, 1), 0.5).half(), rejilla, torch.tensor([2 / (w - 1), 2 / (h - 1)]).view(1, 2, 1, 1))
    ejes = {n: {1: "alto", 2: "ancho"} for n in ("antes", "despues", "salida")}
    torch.onnx.export(rife, tuple(e.cuda() for e in entrada), str(salida / "intermedia.onnx"), opset_version=17, input_names=["antes", "despues", "instante", "rejilla", "paso"], output_names=["salida"],
                      dynamic_axes={**ejes, "rejilla": {2: "alto", 3: "ancho"}})
    for f in sorted(salida.glob("*.onnx")):
        onnx.checker.check_model(str(f))
        print(f.name, f.stat().st_size, sorted({n.op_type for n in onnx.load(f).graph.node}))


main()
