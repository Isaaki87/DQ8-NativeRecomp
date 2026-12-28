# Lanzador: configuración, tarjeta y menús iniciales

Órdenes con `build/bin/DQ8 Native Recomp.exe`; `alchemy` en los ejemplos es ese programa. La ventana, los gráficos y los controles se explican en `docs/VENTANA.md`. La configuración tipada es `alchemy::launch::LaunchConfig`
(`src/launch/config.hpp`) y la sesión, `alchemy::session::run`. Son las piezas que usarán Adventure Launcher y SageTest.

```
alchemy jugar --elf generated/SLES_539.74.elf --iso ISO/DQVIII.iso --perfil ana --inicio nueva --heroe Eva --aspecto 16:9
alchemy jugar ... --perfil ana --inicio cargar --diario 1
alchemy tarjeta listar|crear|exportar|importar ...
```

`alchemy` sin argumentos muestra todas las opciones; las de motor y diagnóstico se explican en `docs/RECOMPILACION.md`. Cada perfil tiene su tarjeta y sus estados en `partidas/<perfil>/`, fuera de Git.

| Inicio | Qué hace |
|---|---|
| `original` | Nada: no crea tarjeta ni toca el mando. Referencia de laboratorio |
| `titulo` | Acepta los ajustes iniciales, pasa los logotipos y para en el menú del título |
| `nueva` | Lo anterior, escribe el nombre y crea la partida en el primer diario libre o en `--diario` |
| `cargar` | Lo anterior y carga `--diario` |

## Cómo se habla con el juego

Con su propio mando. `MenuPilot` lee la RAM, decide y pulsa; **no escribe en la memoria**. Comprueba el efecto de cada paso. Si algo no
es lo esperado, suelta el mando, para la sesión y dice el motivo. Nunca crea sobre un diario ocupado.

Las direcciones del ejecutable PAL están solo en `src/launch/dq8_pal.cpp`, y el programa rechaza cualquier ELF con otro SHA-256.
El runtime común no conoce ninguna.

## Hechos observados en DQ8 PAL

Medidos en el intérprete, con comparaciones de RAM entre dos ejecuciones que solo difieren en una pulsación.

- **Con una partida en la tarjeta, el juego se salta «Screen Size» y «Sound»** y usa los ajustes guardados. Es el mecanismo original.
- Sin tarjeta avisa y pregunta si continuar. Con tarjeta sin formato ofrece formatearla **al guardar**. La tarjeta del perfil ya nace formateada.
- «Create a new adventure log» pide el nombre y **guarda la partida en el propio título**, antes de la introducción.
- Hay 30 diarios en 6 páginas. El diario N está en `BESLES-53974dq8_<N-1>`, con cinco ficheros y 173 918 bytes.
- El nombre tiene de 1 a 8 letras del teclado del juego, en Latin-1.

| Dato (solo lectura) | Dirección |
|---|---|
| Módulo cargado: `MWo3` e identificador, 6 = título | `0x45EC80` |
| Pantalla: 4 ajustes, 0 menú, 1 nombre, 2 ranuras y diarios | `0x4643B0` |
| Aspecto: 0 = 4:3, 1 = 16:9 | `0x40EDE0` |
| Nombre del héroe | `0x409B30` |
| Diario señalado, 0 a 29 | `0x3E0984` |
| Punteros a ventanas: menú, ranura, ajustes y diarios | `0x3E1C5C`, `0x464390`, `0x464394` |
| En la ventana: estado, filas, confirmada, opción | `+0x80`, `+0x110`, `+0x1F2B`, `+0x1F38` |
| Puntero al teclado; texto (16 bits por letra), letras, X, Y | `0x464408`; `+0x14`, `+0x56`, `+0x80`, `+0x84` |

## Límites

- **El aspecto de una partida existente lo decide la partida.** Al cargar, si no coincide con el pedido se avisa. Al crear, si la tarjeta
  ya tiene partidas y el juego toma otro aspecto, se para sin crear nada: hace falta otro perfil o los ajustes del propio juego.
- El sonido inicial se deja en los valores del juego.
- Los menús se recorren a la velocidad del intérprete. Un anfitrión con ventana podrá no presentarlos hasta que el piloto acabe.

## Tarjeta

Imagen de 8 650 752 bytes con ECC. El formato se escribió a partir de la estructura pública del sistema de ficheros y se contrastó con
una tarjeta formateada por el juego: coinciden los campos del superbloque, las tablas de asignación y el ECC de todas las páginas.

- Se importa de `.psu` o de otra tarjeta de 8 MB, con ECC o sin él. Se exporta a `.psu`.
- Solo entran partidas de DQ8 PAL completas. La edición americana se rechaza.
- No se sobrescribe sin `--sobrescribir`, y entonces la tarjeta anterior queda como `.anterior`.
- La escritura es atómica. Un cerrojo impide abrir el mismo perfil en dos procesos.
- El contenido de la partida no se interpreta ni se cambia: si está dañada por dentro, lo dirá el juego.
