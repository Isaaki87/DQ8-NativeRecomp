# Recompilación nativa del EE, overlays y VU

## Generar y compilar

El código traducido es del juego: se genera en el equipo de cada usuario, queda en `generated/` y no se versiona ni se distribuye.
Sin él, el proyecto se configura y compila igual, y usa el intérprete.

```
cmake --preset release && cmake --build build --target eerecomp
python tools/nativo/generar.py
cmake --preset release && cmake --build build
```

`alchemy jugar --cpu auto|interprete|nativo --simd auto|sse2|sse41|avx2`. Por defecto, nativo con la mejor variante que admita la CPU.
Lo que no esté traducido lo ejecuta el intérprete; `--sin-traducir F` lo anota.

## Overlays MWo3

Hay cinco, y todos se cargan en 0x45EC80, uno cada vez. Datos completos y recalculables: `reports/evidencia/inventario_f3.json`
(`tools/nativo/inventario.py`).

| Índice del juego | Fichero | Id. MWo3 | Código / datos / bss (bytes) | Constructores |
|---:|---|---:|---|---:|
| 0 | `TITLE.BIN` | 6 | 19 776 / 1792 / 1536 | 6 |
| 1 | `CASINO.BIN` | 1 | 113 344 / 19 584 / 4992 | 5 |
| 2 | `VIEWER.BIN` | — | **No está en el disco** | — |
| 3 | `BATTLE.BIN` | 5 | 146 624 / 9856 / 7296 | 5 |
| 4 | `MENU.BIN` | 4 | 105 152 / 5376 / 9088 | 4 |
| 5 | `SHOP.BIN` | 3 | 61 888 / 24 704 / 11 392 | 3 |

Cabecera de 64 bytes: magia, id, dirección, código, datos, bss, principio y fin de la tabla de constructores, y nombre.

**Mecanismo, leído en el ELF:**

| Función | Qué hace |
|---|---|
| `0x168190` | Al arrancar, busca los seis ficheros de la tabla `0x3A1440` y guarda su posición en el disco en `0x402070` |
| `0x168910(i)` | Adelanta el cabezal a la posición del overlay `i` |
| `0x100330(ruta, destino)` | Abre, mide, lee entero, cierra, vacía las cachés (`FlushCache` 0 y 2), pone a cero el bss y ejecuta los constructores |
| `0x168950(i)` | Las dos anteriores con el destino de `0x3DF224`. Repite hasta conseguirlo. Hay 13 llamadas directas |
| `0x168510` | Bucle de escenas: 12 escenas, cada una con su overlay, su entrada, su paso y su salida |

- Las escenas 3, 8 y 10 piden `VIEWER.BIN`. *Hipótesis:* restos de depuración, y el id 2 ausente era el suyo. Entrar en ellas no acabaría nunca.
- BATTLE es también el overlay del campo: está cargado mientras se camina. MENU lo sustituye al abrir el menú.

**En nativo:** cada overlay es un módulo de dirección fija. Antes de entrar, el runtime comprueba que las palabras en memoria son las
traducidas; si no, usa el intérprete. Por eso no importa cuál esté cargado ni en qué orden.

## Qué se traduce

| | Instrucciones | Notas |
|---|---:|---|
| ELF | 667 783 | 7504 funciones, 93 994 puntos de entrada |
| Overlays | 111 986 | 169 entradas llamadas desde el ELF |
| Sin traducir y ejecutado | 1 rutina | 0x75000: el juego la copia del ELF (0x39D248) a la zona del núcleo al arrancar. La lleva el intérprete |

## VU

| | Hecho |
|---|---|
| Microcódigo en el ELF | 67 paquetes MPG, 7616 instrucciones, 0x38DA8C–0x39CD78 |
| VU0 micro | Un programa cargado, de 112 instrucciones (0x39C94C). Dos `vcallms`, en 0x13B5BC y 0x13B62C. Lo lleva el intérprete |
| VU0 macro | Dentro del código EE nativo |
| VU1 | 55 programas ejecutados desde el principio hasta el bosque inicial. **Título, menús y vídeos no usan VU1** |

El VU1 se carga por trozos en huecos fijos (0x0, 0x320, 0x960, 0x10E0, 0x1900, 0x2710, 0x3930) que se combinan. Lo que hay que traducir es cada
combinación que se ejecuta, no cada paquete, y por eso los programas se graban jugando:

```
alchemy jugar ... --grabar-vu1 generated/vu1_programas     # solo deja los que falten por traducir
build/bin/vurecomp generated/vu1_programas generated/vu1 generated/vu1_rapido
python tools/nativo/generar.py && cmake --preset release && cmake --build build
```

Desde F4 el VU1 traducido está en el producto: `--vu1 auto|interprete|nativo`. Un programa desconocido lo ejecuta el intérprete, y el resumen
final cuenta los dos: `vu1_traducidas` y `vu1_interpretadas`. Si hay programas enlazados pero no se registra ninguno, el arranque falla en vez de
interpretar en silencio.

**Dos traducciones de cada programa.** `generated/vu1` es la de referencia y da la identidad `+vu1-…` de los guardados rápidos. `generated/vu1_rapido` da el mismo resultado y es la que se compila.
Cualquier mejora va en la rápida, y así los guardados siguen valiendo. La rápida añade:

- Qué escritura de los indicadores de recorte y MAC ve cada lectura, resuelto al traducir. Si depende del camino, se queda el historial de siempre.
- **Dos versiones del programa.** La exacta es la de referencia. La esperanzada no acota los resultados ni acumula indicadores que ya están puestos: vale lo mismo mientras el procesador no avise (MXCSR)
  de desbordamiento o de resultado demasiado pequeño. Lo comprueba antes de cada envío a la gráfica y al acabar. Si avisa, `run()` deshace registros y memoria y repite con la exacta, sin repetir lo ya enviado.
- **La EFU tarda.** El resultado de `ESIN`, `ERLENG` y las demás llega a P entre 11 y 54 ciclos después, y los programas de DQ8 leen mientras tanto el anterior. La traducción lo lleva por ciclos (`EfuPipe`, 2026-12-30). El intérprete del runtime
  todavía lo da al instante: hojas y vallas parpadean con `--vu1 interprete`, y ahí `PS2_VU_CHECK` avisa sin que haya fallo.
- Van solo con la exacta los programas con funciones de la EFU, los muy cortos y las llamadas en que esos indicadores aún no están puestos. Un programa que falla a menudo deja de intentarlo un rato.

Como el EE, el VU1 se compila en tres variantes, SSE2, SSE4.1 y AVX2, y se elige en ejecución. `src/ee/kit/vu1_rapido.hpp` sustituye al compilar operaciones
del runtime por otras más baratas con los mismos bits; no usa cabeceras del compilador porque el kit no trae `stdlib.h`. `PS2_VU_CHECK=n` compara una de cada n llamadas con el intérprete.

## Comparar motores

- `--huellas N:F` anota cada N VBlank el ciclo del EE y la huella de cada parte de la máquina (registros, RAM, núcleo, DMA, VIF, VU, GS,
  IOP, SPU2…). `tools/nativo/comparar.py` señala el primer VBlank y las partes que difieren.
- `tests/diferencial_f3.py` repite lo esencial con el juego real.
- `alchemy_lab` continúa un mismo estado con cualquier motor. Con `--sonido 1` va a velocidad real por la tarjeta de sonido y cuenta los cortes. La tarjeta se queda en memoria y sus estados no los admite Adventure Save.
  `--sin-dibujo 1` avanza deprisa: **ahí la memoria del GS no es la real**.
- `tools/nativo/perfil.py` muestrea un proceso en marcha.
