# Catálogo de los 38 `.MVI` del PAL

Base de la cola de prioridades de ZING Adaptive Cache (`kStory`, en `src/zing/generator.cpp`).

**Cómo se ha hecho.** Imágenes, cadencia y duplicados: medidos descodificando los 38 vídeos de la ISO. Contenido: mirando doce imágenes de cada uno. Momento de los cuatro primeros: medido con el juego en marcha.
Orden del resto: por su contenido y una guía de la aventura ([Almar's Guides](https://almarsguides.com/Retro/Walkthroughs/Ps2/Games/DragonQuestVIIIJourneyoftheCursedKing/)). Su tiempo es una **estimación** a la baja, no una medida.

## Los vídeos

Cada fila son dos ficheros con el mismo número de imágenes: 4:3 y panorámico (`_W`). `L5_CI` y `TAKA` llaman `_B` y `_N` a la versión 4:3.

| Orden | Fichero | Contenido | Imágenes | Duración | Lo antes que sale | Origen |
|---|---|---|---|---|---|---|
| 1 | `L5_CI` | Logotipo de Level-5 | 225 | 9,0 s | 8 s tras elegir idioma, en cada arranque | Medido |
| 2 | `TAKA` | Título: las águilas sobrevuelan la carreta | 625 | 25,0 s | 17 s tras elegir idioma, en cada arranque | Medido |
| 3 | `TOPO` | Prólogo: Dhoulmagus lanza la maldición en Trodain; luego, el ratón en el bosque | 1.968 | 78,7 s | 5 s después de poner el nombre (45 s desde el encendido) | Medido |
| 4 | `P01` | El viaje al atardecer y la llegada a Farebury | 2.825 | 113,0 s | 11 min 55 s pulsando X; se cuenta con 10 min 40 s | Medido |
| 5 | `A06_2` | Trodain tomado por las zarzas; el héroe, de guardia, despierta | 917 | 36,7 s | unas 2 h | Estimado |
| 6 | `602_2` | Dhoulmagus en el balcón y la maldición extendiéndose por el castillo | 1.284 | 51,4 s | unas 2 h | Estimado |
| 7 | `605` | Ishmahri y su arpa ponen a flote el barco antiguo | 3.192 | 127,7 s | unas 2 h 30 min | Estimado |
| 8 | `E904/904_A1`–`A4` | El gran sable llega corriendo: nublado, día, atardecer y noche | 4 × 150 | 6,0 s cada uno | unas 3 h; opcional | Estimado |
| 9 | `E904/904_B1`–`B4` | El gran sable se para y se acicala; los mismos cuatro cielos | 4 × 184 | 7,4 s cada uno | unas 3 h; opcional | Estimado |
| 10 | `1905` | El espejo rompe la oscuridad de las Ruinas Oscuras | 842 | 33,7 s | unas 4 h | Estimado |
| 11 | `STAFF` | Final y créditos | 12.267 | 8 min 10,7 s | unas 9 h | Estimado |
| 12 | `END` | «The End», escrito con pluma | 370 | 12,3 s, **a 30 por segundo** | unas 9 h | Estimado |
| 13 | `EV/URA` | Final alternativo y créditos | 12.267 | 8 min 10,7 s | más de 11 h: exige haber terminado el juego | Estimado |

Total: 76.236 imágenes en 38 ficheros; un jugador solo ve una de las dos versiones, 38.118 imágenes, unos 25 minutos.

**Lo que es seguro y lo que no**
- `A06_2` y `602_2` transcurren en Trodain. Cuál va antes no está comprobado, y da igual para la cola: son seguidos y tienen el mismo plazo.
- Que `EV/URA` sea el segundo final se deduce de su contenido y de su nombre («ura» es «reverso» en japonés). No se ha llegado a él jugando.
- Las horas son hipótesis a la baja. Única referencia: una búsqueda en internet, el 2026-12-27, que resumía partidas rápidas en PS2 de entre 11 h 01 min y 12 h 26 min. Esas páginas no se han abierto, así que el dato **no está verificado**. La guía sitúa Trodain en su capítulo 4, el barco en el 5 y las Ruinas Oscuras entre el 6 y el 7.

## Duplicados y variantes

- **4:3 y panorámico no son el mismo vídeo recortado o estirado:** el encuadre cambia. Entre 4 y 17,5 niveles de diferencia media, sobre 255, en miniaturas de 32 × 28. Hay que restaurarlos por separado, y basta el del formato del jugador.
- **`L5_CI_B` y `L5_CI_W`** son casi iguales (0,96 niveles), pero no idénticos.
- **`STAFF` y `EV/URA`** comparten el 72 % de las imágenes, los créditos. No coinciden bit a bit, porque se comprimieron aparte. Reutilizar unas por otras ahorraría unas 8.900 imágenes, pero no se aplica: enseñaría imágenes que no son las de ese fichero.
- Dentro de cada vídeo hay imágenes repetidas exactas, sobre todo fundidos a negro (en `E904/904_A1_W`, 18 de 150). Esas sí se reutilizan.

## Qué hay que tener antes de empezar una aventura

Una cinemática llega a tiempo si lo que queda por delante en la cola cabe en el tiempo de juego que falta. Con 16:9 y a la cadencia original:

| | A 1 imagen por segundo | A 2 imágenes por segundo |
|---|---|---|
| Se generan antes de `P01` (640 s) | 640 | 1.280 |
| Hacen falta hasta `P01`, incluida | 5.643 | 5.643 |
| Mínimo estricto antes de empezar | **5.003** | **4.363** |
| Cinemáticas a las que afecta | 4 | 4 |
| Holgura de las de Trodain (2.201 imágenes, 7.200 s) | 4.999 s | 6.100 s |
| Cola entera tras las cuatro (32.475 imágenes) | 9 h | 4 h 31 min |

**Resultado: cuatro cinemáticas, `L5_CI`, `TAKA`, `TOPO` y `P01`: 5.643 imágenes, 3 min 46 s de vídeo.** El número no se ha elegido:
- Con tres faltaría `P01`: 2.825 imágenes para 640 segundos de juego. Harían falta 4,4 por segundo.
- Con cinco sobraría `A06_2`: a 1 por segundo, las dos de Trodain están en 37 minutos y no se llega allí en menos de unas dos horas.
- El mínimo estricto deja el final de `P01` para generarlo jugando. No se recomienda: cualquier pausa lo dejaría a medias.

El resultado aguanta aunque las horas estimadas estén muy equivocadas: la quinta solo haría falta si se llegase a Trodain en menos de 37 minutos. Lo que sí lo cambia es jugar sin enchufe, porque entonces ZING no genera.

`alchemy_zing estado` rehace esta cuenta con lo que ya haya en la carpeta. `alchemy_zing generar --primeras auto` prepara justo ese bloque.

## La cola

1. El orden de la tabla.
2. Al ver una cinemática de la aventura, pasan delante las que vienen después. `L5_CI` y `TAKA` no cuentan, porque salen en cada arranque.
3. Las que quedaron atrás van al final: se podrán volver a ver, pero no corren prisa.
4. El cambio de prioridad se aplica al terminar el bloque en curso, dos segundos de vídeo.
