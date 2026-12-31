# Ventana, gráficos y presentación

```powershell
& "build/bin/DQ8 Native Recomp.exe" jugar --elf generated/SLES_539.74.elf --iso ISO/DQVIII.iso --perfil ana --inicio cargar --diario 1 --ventana
```

| Opción | Valores |
|---|---|
| `--api` | `auto` (IronCaps elige), `vulkan`, `d3d12`, `d3d11` |
| `--escala` | `1`, `1.25`, `1.5`, `1.75`, `2`, `3`. **x3 es el máximo**; el lanzador solo ofrece x1 y x2 |
| `--filtro` | `lanczos` (por defecto), `bilineal`, `fsr1` |
| `--hilos` | `3` (emulación, VU1 y render), `2` o `1`. Con cuatro hilos lógicos o más, el motor añade otro que graba las órdenes de la GPU; `COREGS_CORE2_GPU_THREAD=0` lo quita |
| `--pantalla-completa` | Sin bordes. En marcha, F11 o Alt+Intro |
| `--cache-shaders DIR` | Evita recompilar los shaders en cada arranque |
| `--preparar-shaders si\|no` | Con la anterior: antes de empezar, los de la API y la escala elegidas. Por defecto, `no`; el lanzador lo pone siempre |

El sonido y sus opciones: `docs/ECHOAUDIO.md`.

## Controles

| Mando de PS2 | Teclado | Mando XInput |
|---|---|---|
| Palanca izquierda, cruceta | WASD, flechas | Iguales |
| Cruz, círculo, triángulo, cuadrado | K, L, I, J | A, B, Y, X |
| Start, Select | Intro, Retroceso | Start, Back |
| L1, R1, L2, R2 | Q, E, 1, 3 | Iguales |

El teclado solo cuenta con la ventana en primer plano. Mientras `MenuPilot` trabaja, manda él.

## Cómo funciona

- **`src/gfx/window`** no sabe nada del juego. El lanzador podrá usar la misma ventana antes y después de la sesión.
- **`src/gfx/gs_host`** recibe el tráfico GS en orden y dibuja en su hilo. Es el único que toca la GPU, con un solo núcleo, AlchemyGS.
- **Progresivo.** El juego dibuja las 512 líneas completas y mezcla dos circuitos al 50 % para suavizar el parpadeo de un televisor. Se compone el
  cuadro entero sin esa mezcla. No se activan los modos 480p ni se cambia el juego.
- **Dos relojes.** La simulación va a 50 campos por segundo; la ventana presenta a 60 Hz desde el hilo de render y repite una de cada seis.
  Presentar nunca frena al juego.
- **ZoomScaler** lleva la imagen interna al tamaño de la ventana con factor fraccionario y conserva la proporción con bandas.
- Cerrar la ventana termina la sesión con orden. Si el juego está guardando, sigue emulando sin mando hasta que acabe, con 30 s como máximo. Después
  se guarda la suspensión, si se pidió. Si hubiera que volcar una tarjeta a medias, la anterior queda en `tarjeta.ps2.anterior`.

## Límites

- A más de x1 la memoria del GS no es exacta, y los estados llevan lo dibujado a esa escala.
- Con la imagen parada, una pantalla sin VRR muestra bien los 50 campos; en movimiento se nota la repetición, por diseño.
- Si la GPU se pierde a mitad de partida, la sesión se detiene con error y no guarda estados: la memoria gráfica ya no vale. No cambia de API sobre la marcha.
