# VU1: los resultados de la EFU llegan tarde, y algún juego lo aprovecha

Conocimiento reutilizable para otros Native Recomp, por orden del propietario (2026-12-30). Vale para cualquier traductor de microprogramas de VU1.

## El fallo

La EFU es la unidad del VU1 que calcula raíces, inversas, longitudes, seno, arcotangente y exponencial. Deja el resultado en el registro `P`,
pero no al momento: tarda entre 11 y 54 ciclos. Hasta entonces, `MFP` lee **el valor anterior**. No hay bloqueo: solo esperan `WAITP` y otra instrucción de la EFU.

Un traductor que escribe `P` al instante parece correcto y pasa casi todas las pruebas. Falla cuando un programa lanza un cálculo y, mientras tanto, lee el anterior:
es una forma normal de solapar trabajo, y DQ8 la usa.

## Cómo se reconoce

- **Se ve:** hojas, vallas u hierba que parpadean o se deforman de una imagen a otra, con el resto de la escena bien.
- No depende de la API ni de la escala, y se repite en el mismo sitio.
- En el volcado del programa: un `MFP` a menos ciclos de una instrucción de la EFU que su latencia, sin `WAITP` entre medias.

## Latencias aplicadas

| Instrucción | Ciclos |
|---|---:|
| ESADD | 11 |
| ESUM, ESQRT, ERCPR | 12 |
| ERSADD, ELENG, ERSQRT | 18 |
| ERLENG | 24 |
| ESIN | 29 |
| EEXP | 44 |
| EATAN, EATANxy, EATANxz | 54 |

## La corrección

`EfuPipe`, en `external/ps2rt/recomp/vurecomp.cpp`. Guarda el resultado pendiente y el ciclo en que estará listo; `P` conserva el anterior.

1. `issue`: una instrucción de la EFU espera a la que esté en curso.
2. `hold`: calcula, deja `P` como estaba y apunta cuándo llega.
3. `sync`: antes de leer `P`, lo entrega solo si ya ha llegado.
4. `wait`: `WAITP` adelanta el reloj hasta el resultado.

El reloj tiene que contar también las esperas por operandos: contar solo instrucciones adelanta la llegada.

## Cómo se prueba

- `vu1_efu`: programas mínimos que leen `P` antes, justo cuando llega y después, con un control negativo que debe fallar con el modelo antiguo.
- En el juego: la misma vista con la cámara quieta. En la ciudad de día, 40 de 40 imágenes estables.

## Al llevarlo a otro proyecto

- Cambia el código traducido: hay que volver a generar el módulo de la aventura. No cambia el formato de los guardados.
- **El intérprete de este proyecto conserva el comportamiento antiguo.** Corregirlo cambia el runtime e invalidaría los guardados rápidos. En las pruebas ningún programa pasa por él.
- Un proyecto nuevo debería corregir los dos a la vez, antes de tener guardados que proteger.
- **[Hipótesis]** Q (división) tiene una espera parecida y un traductor con este fallo puede tener el mismo ahí. Conviene mirarlo aparte.
