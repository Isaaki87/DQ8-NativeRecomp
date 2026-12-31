# DepthHLE

Contesta en la CPU las lecturas del búfer de profundidad con las que el juego pregunta si algo tapa el sol o una luz. **Experimental y apagado por defecto.** Solo con el Modo mejorado: `--modo pc --depthhle si`. Activarlo por defecto lo decide el propietario.

## Por qué

En campo, ciudad de noche, calle con sol y combate con magia, el juego lee 64 píxeles de profundidad en cada escena y se queda parado hasta que contesta la gráfica. A 60 imágenes, esa espera se paga en imágenes perdidas.

## Piezas

| Pieza | Qué hace |
|---|---|
| `external/irongs/src/hle/depth_hle.*` (`coregs::hle::DepthHle`) | El componente. Recibe paquetes GIF, los apunta y, al llegar la lectura, dibuja solo la zona pedida con las reglas de la referencia en CPU. No conoce el juego ni la API gráfica, y no usa hilos |
| `src/hle/vu1_aparte.*` | Segunda instancia del VIF1 y el VU1: las fuentes del runtime, sin tocar, con otro espacio de nombres |
| `src/cadence/depth_lane.*` | El carril: ejecuta aparte la lista exacta, contesta o pasa la lectura al camino normal, y duerme si el juego no lee |

La lista exacta se interpreta una vez, en el carril; la gráfica recibe solo las imágenes que se ven. Apagado, Cadence usa su bucle de siempre.

## Cuándo no contesta

Siempre a la resolución original, sea cual sea la escala. Si no puede asegurarlo, contesta la gráfica, como hoy:

| Motivo | Caso visto |
|---|---|
| No ha visto el borrado de la profundidad | Al despertar |
| Una textura con huecos, o su paleta, la ha dibujado el juego | 28 de 600 lecturas del combate con magia y 66 del campo largo |
| Otra forma, o no es profundidad | Las 2 de `combate`: capturas de la pantalla entera, 512×448 en color |
| Depende del búfer de color | Ninguno |
| Byte alto desconocido | 108 de 3.115 lecturas del campo largo. Un borrado de 24 bits no toca el byte que los acompaña |

Recién despierto, o tras una negativa, **ensaya**: la lectura va ya al camino normal y el carril calcula aparte si habría acertado; vuelve a contestar cuando un ensayo sale bien. Tras 8 negativas seguidas descansa 30 lecturas. Se duerme a los 12 campos sin lecturas, y con reinicios, guardados y cargas; al dormirse suelta la memoria en su otro hilo. Para despertar le bastan los registros del GS: no baja su memoria de la gráfica, y nada de ella se da por bueno hasta que el juego lo vuelva a subir.

**A otra escala, el respaldo no es la consola:** la profundidad sale de una imagen ampliada y se muestrea en otro punto. En el sol, unas 310 de 470 lecturas dan otro número; la decisión de taparlo cambió en una de unas 235 imágenes. DepthHLE sí da el de la consola.

**Sin DepthHLE, el Modo mejorado leía a veces una intermedia** en lugar de la imagen del juego: a x2, 217 de 470 valores mal. Corregido en F4 (2026-12-30): `Cadence::handle` vuelve a dibujar la escena exacta antes de cualquier lectura.

**Memoria:** 64 MB o 20.000 pasos apuntados, y colas de 32 y 8 MB. Apunta 5-8 MB leyendo y 64 cuando el juego deja de leer. **El proceso entero ocupa más:** de 90 a 290 MB según la escena (informe de F3, A10).

## Probar

```powershell
ctest --test-dir build -R depth_hle
```
```powershell
python tests/integracion_depthhle.py
```

En el laboratorio, `alchemy_lab --cadencia 60 --depthhle comprobar` contesta por el camino normal y compara; `huecos` es el control negativo.

## Pendiente

- El producto empaquetado (`aventura.dll`) no lleva la segunda copia de los programas VU1. Allí `--depthhle si` lo dice y sigue por el camino normal.

**Límite conocido:** en la ROG Ally X, a x2 y 15 W, corta el sonido en el campo largo (informe de F3, sección 16). A 17 W, no.
