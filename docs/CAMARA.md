# Inversión del control de cámara

Dos opciones independientes en Adventure Launcher, Opciones → Controles: **Invertir cámara horizontal** e **Invertir cámara vertical**.
Apagadas por defecto. Se aplican al momento, también desde la pausa, y se guardan en `config/launcher.conf`.

## Lo que ya traía el juego (hecho comprobado)

- La edición PAL tiene su propio ajuste: menú → Misc. → Configuración → CÁMARA, con ↑/↓ y ←/→, «Estándar» o «Invertida».
- Lo guarda en `0x40EE04` (vertical) y `0x40EE05` (horizontal), y lo copia al diario de la iglesia.
- **Solo lo aplica en primera persona.** En tercera persona, la rutina de la cámara (`0x170180`) no lo consulta.

## Cómo se hace

| Vista | Qué se toca |
|---|---|
| Primera persona | El ajuste del propio juego, los dos bytes de arriba |
| Tercera persona | El signo de las velocidades de giro del objeto de la cámara: palanca derecha y L1/R1 |

El código del juego no cambia. Las velocidades solo se escriben si el objeto es una cámara reconocida y tiene los valores originales, con su signo o el
contrario; si no, no se toca nada. Está en `src/launch/dq8_camera.{hpp,cpp}` y se aplica una vez por campo desde la sesión.

**Es una escritura en datos del juego**, pedida por el propietario. Con las dos opciones apagadas los datos son los originales.

## Quién manda

1. Lo elegido en el lanzador, también en una aventura nueva o al cargar un diario con otro valor.
2. Si nunca se ha elegido, el valor que traiga el diario.
3. Si se cambia en el menú del juego, el lanzador lo recoge y lo guarda.

## Alcance

- La cruceta no mueve la cámara en este juego: mueve al personaje. Por eso no se invierte.
- Teclado: Q y E giran como L1 y R1; F, H, T y G son la palanca derecha. T y G son nuevas, para poder usar la vertical sin mando.

## Comprobado

- Campo, ciudad y primera persona: el giro invertido es el simétrico del original.
- Movimiento del personaje con la cruceta: idéntico. Combate y combate con magia: 11 de 11 imágenes iguales en cada uno. Menú del juego: 5 de 5.
  En la memoria solo cambian los propios ajustes.
- Programa real: cambio en la pausa, guardado, recogida del cambio hecho en el menú del juego, diario cargado y aventura nueva.

**Sin probar:** un mando físico. No había ninguno conectado; la palanca se ha probado en el laboratorio, por la entrada de mando del runtime.
