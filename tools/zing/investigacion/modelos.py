# SPDX-License-Identifier: Apache-2.0
# Copyright (c) 2026 DQ8 Native Recomp contributors
# Comparacion de modelos de F8, tal como se uso. Espera pesos, fragmentos y codigo de terceros en cache/zing, que ya no esta: reports/INFORME_OPERACION_ALCHEMY_F8.md
# Modelos de la comparacion con sus pesos originales. Solo investigacion.
import sys, types, torch, torch.nn as nn, torch.nn.functional as F
from pathlib import Path
from torchvision.ops import deform_conv2d
B = Path(__file__).resolve().parent.parent
def mod(name, **k):
    m = types.ModuleType(name); m.__path__ = []; m.__dict__.update(k); sys.modules[name] = m; return m
class BaseModule(nn.Module):
    def __init__(s, init_cfg=None): super().__init__()
class Reg:
    def register_module(s, *a, **k): return lambda c: c
    def register(s, *a, **k): return lambda c: c
class ConvModule(nn.Module):
    def __init__(s, in_channels, out_channels, kernel_size, stride=1, padding=0, norm_cfg=None, act_cfg=None):
        super().__init__(); s.conv = nn.Conv2d(in_channels, out_channels, kernel_size, stride, padding); s.act = nn.ReLU(True) if act_cfg else None
    def forward(s, x): x = s.conv(x); return s.act(x) if s.act else x
class PixelShufflePack(nn.Module):
    def __init__(s, a, b, scale_factor, upsample_kernel):
        super().__init__(); s.f = scale_factor; s.upsample_conv = nn.Conv2d(a, b * scale_factor ** 2, upsample_kernel, padding=(upsample_kernel - 1) // 2)
    def forward(s, x): return F.pixel_shuffle(s.upsample_conv(x), s.f)
class Res(nn.Module):
    def __init__(s, mid_channels=64, res_scale=1.0, num_feat=None):
        super().__init__(); n = num_feat or mid_channels; s.conv1 = nn.Conv2d(n, n, 3, 1, 1); s.conv2 = nn.Conv2d(n, n, 3, 1, 1); s.relu = nn.ReLU(True)
    def forward(s, x): return x + s.conv2(s.relu(s.conv1(x)))
def make_layer(b, n, **k): return nn.Sequential(*[b(**k) for _ in range(n)])
class MDCN(nn.Module):
    def __init__(s, a, b, kernel_size, padding=0, deform_groups=1, **k):
        super().__init__(); s.in_channels, s.out_channels, s.kernel_size, s.stride, s.padding, s.dilation, s.groups, s.deform_groups = a, b, kernel_size, 1, padding, 1, 1, deform_groups
        s.weight = nn.Parameter(torch.zeros(b, a, 3, 3)); s.bias = nn.Parameter(torch.zeros(b))
def mdc(x, off, mask, w, b, stride, pad, dil, g, dg): return deform_conv2d(x, off, w, b, stride, pad, dil, mask)
mod('mmengine', MMLogger=object, print_log=print); mod('mmengine.model', BaseModule=BaseModule); mod('mmengine.model.weight_init', constant_init=lambda *a, **k: None); mod('mmengine.runner', load_checkpoint=None)
mod('mmcv'); mod('mmcv.cnn', ConvModule=ConvModule); mod('mmcv.ops', ModulatedDeformConv2d=MDCN, modulated_deform_conv2d=mdc)
mod('mmagic'); mod('mmagic.registry', MODELS=Reg()); mod('mmagic.models'); mod('mmagic.models.archs', PixelShufflePack=PixelShufflePack, ResidualBlockNoBN=Res); mod('mmagic.models.utils'); mod('mmagic.e'); 
def src(name, path, pkg='mmagic.e'):
    m = types.ModuleType(name); m.__package__ = pkg; sys.modules[name] = m; exec(compile(Path(path).read_text(encoding='utf8'), str(path), 'exec'), m.__dict__); return m
fw = src('mmagic.models.utils.flow_warp', B / 'src/mmagic/flow_warp.py'); sys.modules['mmagic.models.utils'].flow_warp = fw.flow_warp; sys.modules['mmagic.models.utils'].make_layer = make_layer
mod('mmagic.basicvsr'); _bv = src('mmagic.basicvsr.basicvsr_net', B / 'src/mmagic/basicvsr_net.py')
_pp = src('mmagic.e.pp', B / 'src/mmagic/basicvsr_plusplus_net.py'); _rb = src('mmagic.e.rb', B / 'src/mmagic/real_basicvsr_net.py')
mod('basicsr'); mod('basicsr.archs'); mod('basicsr.archs.arch_util', ResidualBlockNoBN=Res, pixel_unshuffle=F.pixel_unshuffle); mod('basicsr.utils'); mod('basicsr.utils.registry', ARCH_REGISTRY=Reg())
_an = src('animesr_arch', B / 'src/AnimeSR-main/animesr/archs/vsr_arch.py', '')
class SRVGG(nn.Module):
    def __init__(s, nc=64, n=16, up=4):
        super().__init__(); L = [nn.Conv2d(3, nc, 3, 1, 1), nn.PReLU(nc)]
        for _ in range(n): L += [nn.Conv2d(nc, nc, 3, 1, 1), nn.PReLU(nc)]
        s.body = nn.ModuleList(L + [nn.Conv2d(nc, 3 * up * up, 3, 1, 1)]); s.up = up
    def forward(s, x):
        o = x
        for l in s.body: o = l(o)
        return F.pixel_shuffle(o, s.up) + F.interpolate(x, scale_factor=s.up, mode='nearest')
class RDB(nn.Module):
    def __init__(s, n=64, g=32):
        super().__init__()
        for i in range(5): setattr(s, f'conv{i+1}', nn.Conv2d(n + i * g, g if i < 4 else n, 3, 1, 1))
    def forward(s, x):
        c = [x]
        for i in range(4): c.append(F.leaky_relu(getattr(s, f'conv{i+1}')(torch.cat(c, 1)), 0.2))
        return s.conv5(torch.cat(c, 1)) * 0.2 + x
class RRDB(nn.Module):
    def __init__(s): super().__init__(); s.rdb1, s.rdb2, s.rdb3 = RDB(), RDB(), RDB()
    def forward(s, x): return s.rdb3(s.rdb2(s.rdb1(x))) * 0.2 + x
class RRDBNet(nn.Module):
    def __init__(s, n=23):
        super().__init__(); c = lambda a=64, b=64: nn.Conv2d(a, b, 3, 1, 1)
        s.conv_first, s.body, s.conv_body, s.conv_up1, s.conv_up2, s.conv_hr, s.conv_last = c(3), nn.Sequential(*[RRDB() for _ in range(n)]), c(), c(), c(), c(), c(64, 3)
    def forward(s, x):
        a = lambda y: F.leaky_relu(y, 0.2); f = s.conv_first(x); f = f + s.conv_body(s.body(f)); up = lambda y: F.interpolate(y, scale_factor=2, mode='nearest')
        return s.conv_last(a(s.conv_hr(a(s.conv_up2(up(a(s.conv_up1(up(f)))))))))
def carga(m, f, pre=('generator_ema.', 'generator.')):
    d = torch.load(B / 'w' / f, map_location='cpu', weights_only=True)
    for k in ('params_ema', 'params', 'state_dict'):
        if k in d: d = d[k]; break
    for p in pre:
        e = {k[len(p):]: v for k, v in d.items() if k.startswith(p)}
        if e: d = e; break
    r = m.load_state_dict(d, strict=False); bad = [k for k in r.missing_keys if 'mean' not in k and 'std' not in k]
    assert not bad, bad[:5]
    if [k for k in r.unexpected_keys if 'step' not in k]: print(f, 'sobran', r.unexpected_keys[:5])
    return m.eval()
def mezcla(d):   # general-x4v3 con su control de ruido: peso d del modelo sin limpieza de ruido
    a = carga(SRVGG(64, 32), 'general.pth'); b = carga(SRVGG(64, 32), 'general_wdn.pth')
    with torch.no_grad():
        for p, q in zip(a.parameters(), b.parameters()): p.mul_(1 - d).add_(q * d)
    return a
FUERA = {  # nombre: (constructor, 'imagen' o 'clip')
 'animevideov3': (lambda: carga(SRVGG(), 'animevideov3.pth'), 'imagen'), 'x4plus': (lambda: carga(RRDBNet(23), 'x4plus.pth'), 'imagen'), 'x4plus_anime': (lambda: carga(RRDBNet(6), 'x4plus_anime.pth'), 'imagen'),
 'general': (lambda: mezcla(0.0), 'imagen'), 'general_n5': (lambda: mezcla(0.5), 'imagen'),
 'animesr': (lambda: carga(_an.MSRSWVSR(64, (5, 3, 2), 4), 'animesr_v2.pth'), 'clip'),
 'bvpp_reds4': (lambda: carga(_pp.BasicVSRPlusPlusNet(64, 7), 'bvpp_reds4.pth'), 'clip'), 'bvpp_vsr': (lambda: carga(_pp.BasicVSRPlusPlusNet(128, 25), 'bvpp_vsr.pth'), 'clip'),
 'bvpp_dec3': (lambda: carga(_pp.BasicVSRPlusPlusNet(128, 25, is_low_res_input=False), 'bvpp_dec3.pth'), 'clip'), 'bvpp_dec1': (lambda: carga(_pp.BasicVSRPlusPlusNet(128, 25, is_low_res_input=False), 'bvpp_dec1.pth'), 'clip'),
 'bvpp_dec2': (lambda: carga(_pp.BasicVSRPlusPlusNet(128, 25, is_low_res_input=False), 'bvpp_dec2.pth'), 'clip'),
 'realbasicvsr': (lambda: carga(_rb.RealBasicVSRNet(64, 20, 20, 5), 'realbasicvsr.pth'), 'clip')}
