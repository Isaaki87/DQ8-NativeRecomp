#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Integración de F5 con el juego real: EchoAudio no cambia la partida, y Adventure Save conserva el sonido.

    python tests/integracion_f5.py [SALIDA.json]     (necesita ISO/, generated/ y build/bin/DQ8 Native Recomp.exe)

Suena por la tarjeta predeterminada, a volumen 0. Los perfiles y las grabaciones son temporales; ninguna partida del usuario se toca."""
import json
import re
import shutil
import subprocess
import sys
import tempfile
import time
import wave
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
import integracion_f4 as f4  # noqa: E402
from integracion_f4 import EXE, caso, casos, huellas, jugar  # noqa: E402

GUARDA, FIN = 6200, 6800
CAMPO = 960  # muestras por campo


def oir(f):
    if not f.exists():
        return np.zeros((0, 2), "<i2")
    with wave.open(str(f)) as w:
        return np.frombuffer(w.readframes(1 << 30), "<i2").reshape(-1, 2)


def salida(f):
    return np.fromfile(f, "<f4", offset=44).reshape(-1, 2) if f.exists() else np.zeros((0, 2), "<f4")


def cola(r):
    m = re.search(r"audio=.*vacios=(\d+) .*recortes=(\d+) .*dispositivo=\"(.*)\"", r["out"])
    return (int(m[1]), int(m[2]), m[3]) if m else (-1, -1, "")


def cerrar_ventana(pid):
    """Lo mismo que pulsar la X, solo en las ventanas de ese proceso"""
    import ctypes
    from ctypes import wintypes
    u = ctypes.windll.user32
    tipo = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)

    def ver(h, _):
        p = wintypes.DWORD()
        u.GetWindowThreadProcessId(h, ctypes.byref(p))
        if p.value == pid and u.IsWindowVisible(h):
            u.PostMessageW(h, 0x10, 0, 0)
        return True
    u.EnumWindows(tipo(ver), 0)


def igual_que(salida, generado):
    """El peor parecido entre lo entregado a la tarjeta y lo generado, en tramos de 20 ms. El retraso no es un numero entero de muestras y la
    correccion de reloj lo mueve muy despacio: se ajusta con los desplazamientos vecinos y su variacion lineal."""
    n, largo, peor = 1 << 21, 960, 1.0
    espectro = np.fft.rfft(salida, n)
    for desde in np.linspace(4800, len(generado) - 48000, 12).astype(int):
        x = generado[desde:desde + 24000]
        if x.std() < 0.002:
            continue
        k = int(np.argmax(np.fft.irfft(espectro * np.conj(np.fft.rfft(x, n)), n)[:len(salida) - largo]))
        v = np.stack([generado[desde + d:desde + d + largo] for d in range(-12, 13)], 1)
        v = np.concatenate([v, v * np.linspace(-1, 1, largo)[:, None]], 1)
        y = salida[k:k + largo]
        peor = min(peor, float(np.corrcoef(v @ np.linalg.lstsq(v, y, rcond=None)[0], y)[0, 1]))
    return peor


def partidas(tarjeta):
    """Una linea por partida, con la huella de su contenido; None si la tarjeta no se lee"""
    r = subprocess.run([str(EXE), "tarjeta", "listar", str(tarjeta)], capture_output=True, text=True, encoding="utf-8")
    return None if r.returncode or "ecc_malos=0" not in r.stdout else [x for x in r.stdout.splitlines() if x.startswith("BE")]


def main():
    base = Path(tempfile.mkdtemp(prefix="alchemy_f5_"))
    try:
        r = jugar(base / "a", "--gs", "hardware", "--inicio", "nueva", "--heroe", "Ocho", "--grabar-mando", base / "a.pad", "--parar-tras-menus")
        caso("piloto", r["rc"] == 0 and "partida creada" in r["out"], f"{r['s']} s")
        lineas = (base / "a.pad").read_text().split("\n")[:-1]
        ultimo = int(lineas[-1].split()[0])
        for v in range(ultimo + 200, FIN, 100):
            lineas += [f"{v} 16384", f"{v + 8} 0"]
        (base / "b.pad").write_text("\n".join(lineas) + "\n", newline="\n")

        def perfil(nombre):
            (base / nombre / "principal").mkdir(parents=True)
            subprocess.run([str(EXE), "tarjeta", "crear", str(base / nombre / "principal/tarjeta.ps2")], check=True, capture_output=True)

        # 1. La misma sesión con cada variante SIMD: el sonido tiene que salir igual muestra a muestra.
        def seguida(simd):
            perfil(simd)
            extra = ("--guardar-estado", f"{GUARDA}:1") if simd == "avx2" else ()
            return jugar(base / simd, "--repetir-mando", base / "b.pad", "--huellas", f"50:{base / simd}.h", "--grabar-audio", base / f"{simd}.wav", "--gs", "hardware",
                         "--simd", simd, "--parar", FIN, *extra)
        simds = ("avx2", "sse41", "sse2")
        with ThreadPoolExecutor(3) as hilos:
            sesiones = dict(zip(simds, hilos.map(seguida, simds)))
        sonidos = {s: oir(base / f"{s}.wav") for s in simds}
        ref = sonidos["avx2"]
        caso("sesion con sonido", all(r["rc"] == 0 for r in sesiones.values()) and len(ref) >= (FIN - 2) * CAMPO, f"{len(ref) / 48000:.1f} s de sonido")
        caso("no usa nada sin emular", all("no_emulado=0" in r["out"] and "cortes_del_juego=0" in r["out"] for r in sesiones.values()))
        caso("mismo sonido en SSE2, SSE4.1 y AVX2", all(np.array_equal(ref, s) for s in sonidos.values()), f"pico {np.abs(ref.astype(int)).max()}")

        # 2. Adventure Save: lo que suena después de reanudar es lo que habría sonado sin parar.
        estado, tarjeta = next((base / "avx2").rglob("*.alcsave")), next((base / "avx2").rglob("tarjeta.ps2"))
        seguido = {v: h for v, h in huellas(base / "avx2.h").items() if v > GUARDA}

        def reanudada(nombre, *extra, comparar=True):
            destino = base / nombre / estado.relative_to(base / "avx2")
            destino.parent.mkdir(parents=True)
            shutil.copy(estado, destino), shutil.copy(tarjeta, base / nombre / tarjeta.relative_to(base / "avx2"))
            return jugar(base / nombre, "--repetir-mando", base / "b.pad", "--reanudar", "1", *(("--huellas", f"50:{base / nombre}.h", "--grabar-audio", base / f"{nombre}.wav") if comparar else ()),
                         "--parar", FIN, *extra)

        def igual_que_seguida(nombre):
            s, v = oir(base / f"{nombre}.wav"), huellas(base / f"{nombre}.h")
            cola_ref = ref[len(ref) - len(s):] if 0 < len(s) <= len(ref) else ref[:0]
            return len(s) >= (FIN - GUARDA - 2) * CAMPO and np.abs(s.astype(int)).max() > 100 and np.array_equal(s, cola_ref) and all(v.get(k) == seguido[k] for k in seguido)
        for api in ("vulkan", "d3d12", "d3d11"):
            r = reanudada(f"r_{api}", "--gs", "hardware", "--api", api)
            caso(f"reanudar conserva el sonido muestra a muestra: {api}", r["rc"] == 0 and igual_que_seguida(f"r_{api}"), f"{(FIN - GUARDA) / 50:.0f} s")

        # 3. Con ventana y tarjeta de sonido, el juego hace exactamente lo mismo que sin ellas.
        r = reanudada("v", "--ventana", "--volumen", "0", "--grabar-salida", base / "v_sal.wav", "--medir-audio", base / "v.med")
        caso("con sonido, la partida es identica", r["rc"] == 0 and igual_que_seguida("v"), cola(r)[2])
        # Comparar captura la maquina entera cada segundo y para el juego unos 30 ms: los cortes se cuentan sin eso, como lo oye el jugador.
        vacios, recortes, tarjeta_sonido = cola(reanudada("v2", "--ventana", "--volumen", "0", comparar=False))
        s = salida(base / "v_sal.wav")
        caso("la tarjeta no se queda sin sonido", vacios == 0 and recortes == 0 and tarjeta_sonido not in ("", "ninguno"), f"vacios={vacios} recortes={recortes}")
        # Lo entregado es lo generado, con un retraso y una correccion de reloj minimos.
        a, b = ref[-(FIN - GUARDA) * CAMPO:, 0].astype(float) / 32768, s[:, 0].astype(float)
        parecido = igual_que(b, a)
        caso("lo que llega a la tarjeta es lo que genera la SPU2", parecido > 0.9999, f"parecido minimo {parecido:.6f}")
        r = reanudada("m", "--ventana", "--sin-sonido")
        caso("sin sonido, la partida es identica", r["rc"] == 0 and igual_que_seguida("m") and "dispositivo" not in r["out"])

        # 4. Guardar y suspender mientras suena.
        r = reanudada("g", "--ventana", "--volumen", "0", "--guardar-estado", f"{GUARDA + 210}:2", "--guardar-estado", f"{GUARDA + 410}:rapido", "--suspender-al-salir")
        caso("guardar dos estados no cambia la partida", r["rc"] == 0 and r["out"].count("estado-guardado") == 3 and igual_que_seguida("g"))
        r = reanudada("g2", "--ventana", "--volumen", "0", "--guardar-estado", f"{GUARDA + 210}:2", "--guardar-estado", f"{GUARDA + 410}:rapido", "--suspender-al-salir", comparar=False)
        caso("guardar dos estados sin cortar el sonido", r["rc"] == 0 and r["out"].count("estado-guardado") == 3 and cola(r)[0] == 0, f"vacios={cola(r)[0]}")
        r = jugar(base / "g", "--ventana", "--volumen", "0", "--reanudar", "suspension", "--parar", FIN + 200, "--grabar-audio", base / "s.wav")
        caso("reanudar la suspension con sonido", r["rc"] == 0 and "estado-cargado" in r["out"] and cola(r)[0] == 0 and len(oir(base / "s.wav")) >= 198 * CAMPO, f"rc={r['rc']} vacios={cola(r)[0]} campos={len(oir(base / 's.wav')) / CAMPO:.0f}")
        # Cargar otro estado sin cerrar: el sonido sigue desde ahí, sin restos de lo anterior en la partida.
        r = jugar(base / "g", "--ventana", "--volumen", "0", "--repetir-mando", base / "b.pad", "--reanudar", "1", "--cargar-estado", f"{GUARDA + 100}:2", "--grabar-audio", base / "c.wav", "--parar", FIN)
        s = oir(base / "c.wav")
        n = (FIN - GUARDA - 210 - 2) * CAMPO
        caso("cargar un estado mientras suena", r["rc"] == 0 and r["out"].count("estado-cargado") == 2 and len(s) > n and np.array_equal(s[-n:], ref[-n:]), f"vacios={cola(r)[0]}")

        # 5. Defectos que hallo la revision de F4. Cerrar la ventana mientras el juego guarda no puede dejar una partida a medias.
        guardando, enteras, malas, sin_acabar, completa = 0, 0, [], 0, partidas(next((base / "a").rglob("tarjeta.ps2")))

        def cortar(i):
            d = base / f"x{i}"
            q = subprocess.Popen([str(EXE), "jugar", "--elf", str(f4.RAIZ / "generated/SLES_539.74.elf"), "--iso", str(f4.RAIZ / "ISO/DQVIII.iso"), "--perfiles", str(d), "--reloj", "1166400000",
                                  "--cache-shaders", str(f4.RAIZ / "cache/shaders"), "--ventana", "--sin-ritmo", "--inicio", "nueva", "--heroe", "Ocho", "--tiempos", str(base / f"x{i}.t")],
                                 stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True, encoding="utf-8")
            fin = time.time() + 100
            while time.time() < fin and q.poll() is None:  # el piloto termina de escribir sobre el campo `ultimo`
                try:
                    v = int((base / f"x{i}.t").read_text().rstrip("\n").split("\n")[-2].split()[0])
                except (OSError, IndexError, ValueError):
                    v = 0
                if v >= ultimo - 330 + 40 * i:
                    break
                time.sleep(0.01)
            cerrar_ventana(q.pid)
            return q.communicate(timeout=120)[0], d / "principal/tarjeta.ps2"
        with ThreadPoolExecutor(3) as hilos:
            for texto, t in hilos.map(cortar, range(12)):
                guardando += "se le deja acabar" in texto
                sin_acabar += "resultado=" not in texto
                hay = partidas(t)
                enteras += hay == completa
                if hay is None or hay not in ([], completa):  # o no llego a empezar, o esta igual que si nadie hubiera cerrado
                    malas.append(t.parent.parent.name)
        caso("cerrar mientras el juego guarda", completa and guardando > 0 and enteras > 0 and not malas and not sin_acabar, f"12 cierres, {guardando} con el guardado en marcha, {enteras} con la partida completa, partidas a medias: {malas or 'ninguna'}")

        # Un fallo de la GPU termina la sesion y no deja estados con la memoria grafica desfasada.
        import os
        os.environ["ALCHEMY_PRUEBA_FALLO_GPU"] = str(GUARDA + 60)
        r = reanudada("gpu", "--gs", "hardware", "--guardar-estado", f"{GUARDA + 60}:2", "--suspender-al-salir")
        del os.environ["ALCHEMY_PRUEBA_FALLO_GPU"]
        quedan = sorted(f.stem for f in (base / "gpu").rglob("*.alcsave"))
        v = int(re.search(r"resultado=\w+ vblank=(\d+)", r["out"])[1])
        caso("un fallo de GPU termina la sesion", r["rc"] != 0 and "la GPU ha fallado" in r["out"] and v < GUARDA + 80 and quedan == ["1"], f"campo {v}, estados: {quedan}")
    finally:
        shutil.rmtree(base, ignore_errors=True)
    if len(sys.argv) > 1:
        Path(sys.argv[1]).write_text(json.dumps({"casos": casos}, indent=1, ensure_ascii=False) + "\n", encoding="utf-8", newline="\n")
    malos = sum(not c["ok"] for c in casos)
    print(f"{len(casos) - malos} de {len(casos)}")
    return 1 if malos else 0


if __name__ == "__main__":
    sys.exit(main())
