# WHACK: valores de la partida y trucos

Solo para la edición PAL SLES-53974. Todo empieza **apagado**; sin órdenes, WHACK no lee ni escribe nada del juego.

## Claves

La misma sintaxis, `clave=valor`, sirve para la línea de órdenes, el canal del lanzador y la API.

| Valor de la partida | Clave | Límites |
|---|---|---|
| Oro | `oro` | 0 a 99 999 999 |
| Fichas de casino | `fichas` | 0 a 99 999 999 |
| Experiencia | `exp.heroe`, `exp.yangus`, `exp.jessica`, `exp.angelo` | De lo que pide su nivel actual a 16 777 215 |
| Puntos de habilidad | `habilidad.PERSONAJE.N`, N de 1 a 5 | 0 a 100 |

Son los topes que aplica el propio juego. Lo que se salga se rechaza con su motivo y no cambia nada.

| N | Héroe | Yangus | Jessica | Angelo |
|---|---|---|---|---|
| 1 | Swords | Axes | Knives | Swords |
| 2 | Spears | Clubs | Whips | Bows |
| 3 | Boomerangs | Scythes | Staves | Staves |
| 4 | Fisticuffs | Fisticuffs | Fisticuffs | Fisticuffs |
| 5 | Courage | Humanity | Sex Appeal | Charisma |

- **Experiencia.** El juego sube los niveles que correspondan al ganar el siguiente combate, con sus mensajes y mejoras. Nunca baja de nivel, y por eso no se admite menos de lo que pide el actual.
- **Habilidad.** El juego reparte los puntos al subir de nivel y no guarda ninguno suelto: se edita lo que hay en cada rama. Las técnicas salen de ese número.

| Truco | Clave | Qué hace |
|---|---|---|
| HP infinito | `hp-infinito=si\|no` | Tras cada golpe, el personaje queda al máximo. El daño se ve como siempre |
| MP infinito | `mp-infinito=si\|no` | Se reponen en cada campo |
| Tensión máxima | `tension-maxima=si\|no` | El grupo está siempre a 100 |
| Enemigos de un golpe | `un-golpe=si\|no` | Cualquier daño los derrota por la vía normal del juego |
| Experiencia y oro | `multiplicar-exp`, `multiplicar-oro` = 1, 2, 3, 5, 10 | Multiplica lo que da cada enemigo antes de repartirlo; el mensaje de victoria enseña ya el total |
| Sin encuentros | `sin-encuentros=si\|no` | Mantiene lleno el contador de encuentros aleatorios |

### Lo que no hacen

- HP infinito no levanta a quien ya ha caído ni evita las muertes instantáneas, que no pasan por el daño.
- «Un golpe» necesita que el ataque haga al menos 1 de daño. También vale si un enemigo hiere a otro.
- «Sin encuentros» no toca los combates de la historia: no usan ese contador. Los monstruos visibles en el mapa tampoco deberían, según el código; no se ha jugado.
- Quitar la tensión máxima no borra la acumulada: se gasta en el siguiente ataque.
- **Con el intérprete** no hay HP infinito, «un golpe» ni multiplicadores; se avisa. El motor nativo, el de por defecto, los admite todos.

## Uso

```
alchemy jugar … --whack oro=50000 --whack hp-infinito=si --whack multiplicar-exp=3
```

Los trucos rigen desde el arranque. Los valores se aplican un segundo después de que haya partida.

## API para Adventure Launcher

### Canal del perfil

Con `--whack canal`, la sesión atiende órdenes en `<perfil>/whack/` mientras se juega:

1. El lanzador escribe `ordenes.tmp` y lo renombra a `ordenes.txt`: una orden por línea y, si quiere, `id=TEXTO` para reconocer la respuesta. Sin más líneas, es una consulta.
2. La sesión lo retira en menos de 0,2 s, ejecuta las órdenes y escribe `estado.json`.

```json
{
  "version": 1,
  "id": "7",
  "en_partida": true,
  "partida_modificada": true,
  "motor_admite_todo": true,
  "trucos": {"hp-infinito": true, "mp-infinito": false, "tension-maxima": false, "un-golpe": false, "sin-encuentros": false, "multiplicar-exp": 1, "multiplicar-oro": 1},
  "valores": {"oro": 50000, "fichas": 0, "exp.heroe": 45, "habilidad.heroe.1": 0},
  "diarios_modificados": [3],
  "errores": []
}
```

`valores` trae las 26 claves, y sale vacío en el título y durante el arranque. Cada orden se resuelve por separado: un error no impide las demás.

### C++

`src/whack/whack.hpp`: `Whack::value`, `values`, `apply`, `cheats` y `tick`; `report` da el JSON. Solo desde el hilo que simula.
Un lanzador en el mismo proceso puede llenar `LaunchConfig::whack` y `whack_channel`, y usar el canal igualmente.

## Partidas modificadas

`<perfil>/whack/marcas.txt` guarda la huella de los diarios y estados que WHACK ha tocado. La tarjeta y los `.alcsave` no cambian de formato y **todo se carga igual**.

- Se marca un diario si al guardarlo había algún truco activo o se había cambiado un valor, aunque fuera en otra sesión: al cargar un diario o estado marcado, la marca se hereda.
- Va por contenido: una copia restaurada en el mismo perfil la conserva. En otro perfil, o al exportar la partida, no viaja.
- Es una ayuda, no una protección: quien borre el fichero borra las marcas.
- Si se vuelve a grabar encima desde una partida sin tocar, el diario queda sin marca.

## Cómo funciona

Direcciones, en `src/whack/pal.hpp`, halladas observando el juego en marcha y leyendo su propio código. Solo valen para el ejecutable cuya huella exige la sesión.

| Dato | Dónde |
|---|---|
| Oro; fichas | `0x409B40`; `0x40ED50` |
| Personajes, 0x68 bytes cada uno | `0x409B70` |
| Experiencia que pide cada nivel | `0x41E5E0` |
| Combatientes, 32 de 0x590 bytes | `0x421AD0` |
| Enemigos para la recompensa | `0x42D940` |
| Contador de encuentros; su valor inicial | `0x421434`; `0x421438` |

Casi todo se hace escribiendo datos entre dos campos. Dos cosas no pueden: el juego resuelve un turno entero en un solo campo, así que reponer HP después llegaría tarde.
Para esas se envuelven, al compilar, dos funciones originales: sumar HP (`0x35DB60`) y calcular la recompensa (`0x3583B0`). `src/whack/ee_hooks.cpp` prepara los datos y
llama a la original. **Ni el código generado ni el motor cambian**, y los guardados rápidos anteriores siguen valiendo. Apagado, cuesta una comparación por llamada.

## Pruebas

- `whack_test`, en `ctest`: límites, activación, desactivación, desbordamientos y marcas, con una memoria inventada. Lleva control negativo.
- `python tests/integracion_whack.py`, unos 3 minutos: canal, guardar en la iglesia, volver a cargar, reanudar y comparar con WHACK apagado.
- `alchemy_lab --whack "clave=valor;…"` para ensayos sobre un estado.
