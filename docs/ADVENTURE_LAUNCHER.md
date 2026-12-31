# Adventure Launcher

La interfaz de DQ8 Native Recomp: menú, instalación, pausa, partidas y opciones, en la misma ventana y el mismo proceso que el juego.

## Aviso legal

Proyecto independiente y no oficial, hecho por aficionados. Hace falta una copia legítima de Dragon Quest VIII para PlayStation 2, edición europea PAL. No incluye el juego, no facilita su descarga y no respalda la piratería.
Dragon Quest y sus elementos pertenecen a sus titulares. Sin relación con Square Enix. El texto completo está en Créditos, Información legal.

## Instalar

1. Descomprime la carpeta donde quieras. No hay que instalar nada más.
2. Copia tu ISO en `ISO`, o elígela cuando el programa la pida. Se lee donde está: ni se copia ni se modifica.
3. Abre `DQ8 Native Recomp.exe`, acepta el aviso y elige «Recompilar juego». Tarda alrededor de un minuto en un Ryzen 7 5700X3D; más en un equipo modesto. Se puede cancelar y seguir después.
4. «Nueva aventura»: nombre, idioma, formato y modo. Los menús originales se recorren solos.

Hace falta Windows 11 o 10 de 64 bits, una tarjeta gráfica con Vulkan, Direct3D 12 o 11, y 1 GB libre. Con las cinemáticas restauradas, más.

## Jugar

| Acción | Mando | Teclado |
|---|---|---|
| Menú de pausa | Start, Menu, Options o + | Esc |
| Navegar, aceptar, atrás | Cruceta o palanca, y los botones que se ven abajo | Flechas, Intro, Esc |

Con «Start clásico», en Opciones, Controles, una pulsación corta habla con los compañeros, como en el original, y una larga abre la pausa.

- **Guardar partida** en la pausa guarda ese instante. Las partidas de iglesia las guarda el juego, como siempre. Se ven todas juntas.
- **Continuar aventura** elige la más reciente que se pueda cargar.
- Un guardado rápido hecho antes que una partida de iglesia posterior no se carga, para no pisarla. No se borra: se explica y se ofrece la de iglesia.
- Un guardado rápido puede dejar de valer al actualizar. Las partidas de iglesia valen siempre.
- **Preparando los gráficos:** al empezar se compilan los sombreadores que falten para la API y la resolución interna elegidas. Se guardan en `cache/shaders` y no se repiten. «Empezar ya» no espera: el resto se compila jugando.
- **Trucos:** apagados siempre al empezar o cargar. Usarlos marca la partida.

## Opciones

Se guardan en `config/launcher.conf`. Todas se aplican sin cerrar el programa, salvo las cinemáticas, que se eligen al abrir.

**Gráficos en la misma sesión:** API, resolución interna, escalador, VSync, textos HD, modo y límite de imágenes cambian al volver de la pausa, en unos dos segundos. La partida sigue en el mismo instante: se copia la máquina en memoria, se rehace la parte gráfica y se devuelve. Una API o resolución interna nueva puede pedir antes la preparación de sombreadores, de hasta un par de minutos la primera vez; «Empezar ya» la salta. Si los ajustes nuevos no arrancan en ese equipo, vuelven los anteriores y se avisa.

**Cámara:** dos inversiones independientes en Controles, `docs/CAMARA.md`.

 El idioma es el de Windows salvo que se elija otro; si no es español, inglés, francés, alemán o italiano, inglés.
El juego solo cambia de idioma al empezar o cargar una partida de iglesia: un guardado rápido conserva el suyo.

**Cinemáticas:** con calidad «Original» se ven las del disco. Con otra, las que estén preparadas; las demás, originales.

## Actualizaciones

Al abrir se consulta la lista de Releases del repositorio oficial, `kReleases` en `src/launcher/version.hpp`, y se elige la versión más alta, experimentales incluidas. El ajuste `versiones` de `config/launcher.conf` pone otra dirección; vacío, la oficial. Solo HTTPS, salvo un servidor del propio equipo.

La publicación lleva un `.zip` con el contenido de la carpeta del producto, suelto o dentro de una única carpeta, y su `digest` SHA-256; sin él se rechaza. Una línea de las notas, `compatibilidad: modulo=ID runtime=ps2rt-ID`, dice si hará falta recompilar y si valen los guardados rápidos.
Nada se descarga sin permiso. La versión nueva se comprueba y se hace arrancar antes de sustituir nada. Si la sustitución se corta, o la nueva no llega a su menú, al abrir vuelve la anterior. Se puede volver a mano desde Actualizaciones.
Partidas, configuración, ISO, cinemáticas, aventura recompilada y recursos no se tocan nunca.

Si lo abre RecompLauncher, las versiones las pone él: `docs/RECOMPLAUNCHER.md`.

## Temas

`temas/NOMBRE/tema.conf`: logotipo, fondo, colores, fuente, posiciones, velocidad y música, sin recompilar. `aventura` es el oficial; `pergamino` no usa recursos ajenos.
El logotipo, el mapa y el icono oficiales están en `recursos/`, fuera de Git y del paquete, hasta revisar sus derechos.

## Para desarrollar

Compilar y montar el producto: `docs/COMPILAR.md`. Pruebas con guion: `docs/ESTADO_F11.md`.
