#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Perfil por muestreo de un DQ8 Native Recomp.exe en marcha (Windows). No modifica el juego: detiene cada hilo unos microsegundos,
anota dónde está y lo suelta. Los nombres salen del mapa del enlazador, build/bin/DQ8 Native Recomp.map.
Uso: python tools/nativo/perfil.py SEGUNDOS SALIDA.txt [--espera SEGUNDOS] -- opciones de `alchemy jugar`
     con --lab en vez de --, las opciones son las de alchemy_lab."""
import bisect
import collections
import ctypes as C
import ctypes.wintypes as W
import re
import subprocess
import sys
import time
from pathlib import Path

RAIZ = Path(__file__).resolve().parents[2]
k = C.WinDLL("kernel32", use_last_error=True)
ps = C.WinDLL("psapi", use_last_error=True)
k.OpenThread.restype = k.CreateToolhelp32Snapshot.restype = W.HANDLE
for f in (k.SuspendThread, k.ResumeThread, k.CloseHandle):
    f.argtypes = [W.HANDLE]
k.GetThreadContext.argtypes = [W.HANDLE, C.c_void_p]
k.GetThreadTimes.argtypes = [W.HANDLE] + [C.c_void_p] * 4


class Entrada(C.Structure):
    _fields_ = [("size", W.DWORD), ("usage", W.DWORD), ("tid", W.DWORD), ("pid", W.DWORD), ("pri", W.LONG), ("d", W.LONG), ("f", W.DWORD)]


k.Thread32First.argtypes = k.Thread32Next.argtypes = [W.HANDLE, C.POINTER(Entrada)]


def hilos(pid):
    s = k.CreateToolhelp32Snapshot(4, 0)
    e = Entrada(size=C.sizeof(Entrada))
    out, ok = [], k.Thread32First(s, C.byref(e))
    while ok:
        if e.pid == pid:
            out.append(e.tid)
        ok = k.Thread32Next(s, C.byref(e))
    k.CloseHandle(s)
    return out


def simbolos(mapa):
    out = []
    for l in open(mapa, encoding="utf-8", errors="replace"):
        m = re.match(r"\s*[0-9a-f]{4}:[0-9a-f]{8}\s+(\S+)\s+([0-9a-f]{16})\s+(.*)", l)
        if m:
            out.append((int(m[2], 16), m[1], m[3].split()[-1] if m[3].split() else ""))
    out.sort()
    base = int(re.search(r"Preferred load address is ([0-9a-f]+)", mapa.read_text(errors="replace"))[1], 16)
    return [x[0] - base for x in out], out


def tiempo_cpu(h):
    t = [C.c_uint64() for _ in range(4)]
    k.GetThreadTimes(h, *[C.byref(x) for x in t])
    return t[2].value + t[3].value


def main():
    segundos, salida = float(sys.argv[1]), Path(sys.argv[2])
    espera = 0.0
    args = sys.argv[3:]
    if args[0] == "--espera":
        espera, args = float(args[1]), args[2:]
    lab = args[0] == "--lab"
    exe = RAIZ / "build/bin" / ("alchemy_lab.exe" if lab else "DQ8 Native Recomp.exe")
    p = subprocess.Popen([str(exe), *([] if lab else ["jugar"]), *args[1:]], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        time.sleep(1 + espera)
        mods, n = (W.HMODULE * 512)(), W.DWORD()
        h = k.OpenProcess(0x410, False, p.pid)
        ps.EnumProcessModules.argtypes = [W.HANDLE, C.c_void_p, W.DWORD, C.c_void_p]
        ps.EnumProcessModules(h, mods, C.sizeof(mods), C.byref(n))
        base = mods[0]
        dirs, sim = simbolos(exe.with_suffix(".map"))
        ps.GetModuleBaseNameA.argtypes = [W.HANDLE, W.HMODULE, C.c_char_p, W.DWORD]
        nombres = []
        for m in mods[1:n.value // C.sizeof(W.HMODULE)]:
            t = C.create_string_buffer(80)
            ps.GetModuleBaseNameA(h, m, t, 80)
            nombres.append((m, t.value.decode()))
        nombres.sort()
        k.ReadProcessMemory.argtypes = [W.HANDLE, C.c_void_p, C.c_void_p, C.c_size_t, C.c_void_p]
        C.WinDLL("winmm").timeBeginPeriod(1)
        texto = [i for i, x in enumerate(sim) if ".obj" in x[2]]
        limite = dirs[texto[-1]]
        pila = (C.c_uint64 * 512)()

        def de_fuera(rip, rsp):
            """Un sitio fuera del programa: su modulo y la primera direccion de retorno de la pila que cae en codigo nuestro (aproximado)."""
            i = bisect.bisect_right(nombres, (rip, "~")) - 1
            modulo = nombres[i][1] if i >= 0 else "?"
            leido = C.c_size_t()
            k.ReadProcessMemory(h, rsp, pila, C.sizeof(pila), C.byref(leido))
            for v in pila[:leido.value // 8]:
                r = v - base
                if 0x1000 < r < limite:
                    j = bisect.bisect_right(dirs, r) - 1
                    if ".obj" in sim[j][2] and 0 < r - dirs[j] < 0x20000 and not sim[j][1].startswith(("??_7", "??_C", "__real")):
                        return (f"[{modulo}] <- {sim[j][1]}", f"{modulo}")
            return (f"[{modulo}]", modulo)
        hs = {t: k.OpenThread(0x4A, False, t) for t in hilos(p.pid)}
        antes = {t: tiempo_cpu(x) for t, x in hs.items()}
        buf = C.create_string_buffer(1232 + 16)
        ctx = (C.addressof(buf) + 15) & ~15
        cuenta = collections.defaultdict(collections.Counter)
        fin = time.time() + segundos
        while time.time() < fin and p.poll() is None:
            for t, x in hs.items():
                if k.SuspendThread(x) == 0xFFFFFFFF:
                    continue
                C.c_uint32.from_address(ctx + 0x30).value = 0x100001  # CONTEXT_CONTROL
                ok = k.GetThreadContext(x, ctx)
                rip = C.c_uint64.from_address(ctx + 0xF8).value
                fuera = None if 0 <= rip - base < 0x20000000 else de_fuera(rip, C.c_uint64.from_address(ctx + 0x98).value)
                k.ResumeThread(x)
                if ok:
                    r = rip - base
                    i = bisect.bisect_right(dirs, r) - 1
                    cuenta[t][fuera or (sim[i][1], sim[i][2])] += 1
            time.sleep(0.001)
        cpu = {t: (tiempo_cpu(x) - antes[t]) / 1e7 for t, x in hs.items()}
    finally:
        p.kill()
    with open(salida, "w", encoding="utf-8") as f:
        for t, s in sorted(cpu.items(), key=lambda v: -v[1]):
            if s < 0.02 * segundos:
                continue
            total = sum(cuenta[t].values())
            print(f"hilo {t}: {100*s/segundos:.0f} % de un núcleo, {total} muestras", file=f)
            objs = collections.Counter()
            for (fn, ob), c in cuenta[t].items():
                objs["código EE nativo" if "gen_" in fn or "unit_" in ob else ob or fn] += c
            for o, c in objs.most_common(14):
                print(f"  {100*c/total:5.1f} %  {o}", file=f)
            print("  -- funciones", file=f)
            for (fn, ob), c in cuenta[t].most_common(45):
                print(f"  {100*c/total:5.1f} %  {fn[:110]}  [{ob}]", file=f)
    print(salida.read_text(encoding="utf-8"))


if __name__ == "__main__":
    main()
