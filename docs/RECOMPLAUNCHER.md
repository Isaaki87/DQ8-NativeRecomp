# RecompLauncher

[RecompLauncher](https://recomplauncher.com) instala, actualiza y abre recompilaciones. `recomplauncher.json`, en la raíz del repositorio y del paquete, le dice cómo tratar esta. Sin él, el programa funciona como siempre: `lanzador` sin opciones no cambia.

## Órdenes

```powershell
& "DQ8 Native Recomp.exe" preparar --iso "D:\Juegos\DQVIII.iso" --datos "D:\datos" --acepto-aviso-legal
```

`preparar` hace lo mismo que «Recompilar juego», sin ventana. Escribe el avance como `progress 0.42 texto`. Si ya está hecho para esta versión, dice `progress 1 Already built` y sale con 0. Un disco que no vale: `wrong-input game motivo`. Al fallar sale con otro código y la última línea es el motivo. Se puede cortar: la vez siguiente aprovecha las piezas terminadas. Sin el aviso legal aceptado no toca el disco.

```powershell
& "DQ8 Native Recomp.exe" lanzador --jugar --iso "D:\Juegos\DQVIII.iso" --datos "D:\datos"
```

`--jugar` va directo al menú de título del juego; la pausa del lanzador sigue ahí. Si falta el disco, el aviso legal o la recompilación, se abre el menú normal. `--iso` vale para esa sesión y no cambia la configuración. Las opciones admiten también `--iso=RUTA`.

## Con `RECOMPLAUNCHER=1`

- Los datos van a `RECOMPLAUNCHER_DATA`, salvo que se dé `--datos`.
- No se consultan, descargan ni restauran versiones: eso lo hace RecompLauncher.
- No se ofrece crear un acceso directo: abriría el juego sin sus datos.

## Decisiones

- **Partidas en la nube:** la tarjeta de memoria y las marcas de WHACK. Los guardados rápidos no: contienen memoria del juego, y ningún dato del juego sale del equipo.
- **Ajustes:** `launcher_test` comprueba que cada clave y valor del manifiesto es de los que lee `src/launcher/settings.cpp`, y que los de fábrica coinciden.
- **Disco:** se reconoce por `SLES_539.74`. No se dan huellas del volcado (`dumps`): no se ha podido leer la ficha de Redump para contrastarlas.

## Sin probar

La aplicación RecompLauncher de verdad, y Linux o Steam Deck con Proton.
