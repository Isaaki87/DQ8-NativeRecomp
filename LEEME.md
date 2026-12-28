# DQ8 Native Recomp

**[Presentación completa en español](https://github.com/Isaaki87/DQ8-NativeRecomp/blob/main/README.es.md)** · [English](README.md) · Versión 0.0.1, **experimental**

Una versión no oficial de Dragon Quest VIII para Windows, que se crea en tu equipo a partir de tu disco por recompilación estática.

**[Descargar la v0.0.1](https://github.com/Isaaki87/DQ8-NativeRecomp/releases/tag/v0.0.1)** · [Comunicar un problema](https://github.com/Isaaki87/DQ8-NativeRecomp/issues/new/choose)

> **Experimental.** Esta versión no superó la certificación final del propio proyecto: no se ha visto terminar una instalación completa desde el paquete final, y solo se ha medido en un equipo. Cuenta con encontrar fallos.

## Adventure Launcher

| | |
|---|---|
| ![Menú principal](docs/img/launcher-menu.jpg) | ![Opciones gráficas](docs/img/launcher-graphics.jpg) |
| ![Recompilando](docs/img/launcher-recompile.jpg) | ![Opciones de cinemáticas](docs/img/launcher-cutscenes.jpg) |

## Aviso legal

Es un proyecto independiente y no oficial, hecho por aficionados. No está afiliado a Square Enix ni respaldado por ella. Dragon Quest y sus elementos originales pertenecen a sus titulares.

**No incluye el juego** ni ninguna parte de él: ni imagen del disco, ni código traducido, ni música, texturas o vídeos. Necesitas tu propia copia legítima de la edición europea PAL para PlayStation 2. El proyecto no ayuda a conseguirla y no respalda la piratería. Ni la ISO ni ningún dato sobre ella salen de tu equipo.

El logotipo, el mapa y el icono que enseña el lanzador en el paquete y en las capturas no son obra del proyecto. Pertenecen a sus titulares, se usan sin su respaldo y la licencia del proyecto **no** los cubre. No están en el código fuente de este repositorio. Si tienes los derechos y quieres que se retiren, abre una incidencia.

No compartas las carpetas `aventura`, `cinematicas` ni `partidas`: contienen material hecho a partir de tu disco.

## Qué necesitas

- La **edición europea PAL, SLES-53974**, en un fichero ISO. Ninguna otra funciona.
- Windows 10 u 11 de 64 bits, con procesador x86-64.
- Una tarjeta gráfica con Direct3D 11, Direct3D 12 o Vulkan.
- Alrededor de 1,5 GB libres. Con cinemáticas restauradas, más.

Solo se ha medido en un equipo: Ryzen 7 5700X3D, RTX 4080 SUPER y Windows 11. No se conocen los requisitos mínimos.

## Instalar y jugar

1. Descarga el ZIP desde [Releases](https://github.com/Isaaki87/DQ8-NativeRecomp/releases) y, si quieres, compruébalo con su fichero `.sha256`: `Get-FileHash fichero.zip` en PowerShell.
2. Descomprime todo en una carpeta donde puedas escribir, no en `Archivos de programa`.
3. Abre `DQ8 Native Recomp.exe`. El programa no está firmado y Windows puede avisarte.
4. Acepta el aviso y elige tu ISO, o cópiala antes en la carpeta `ISO`. Se lee donde está: ni se copia ni se cambia.
5. Elige **Recompilar juego**. Tarda unos minutos y solo hace falta una vez. Se puede cancelar y seguir después.
6. Elige **Nueva aventura**.

El idioma es el de Windows, entre los cinco del disco: español, inglés, francés, alemán e italiano. Con cualquier otro, inglés. Se cambia en Opciones.

Start, o Esc, abre la pausa. Funciona con mando, teclado o ratón.

## Características

| | |
|---|---|
| Modo original | El de por defecto. El ritmo y las imágenes de la consola PAL |
| Modo mejorado | Hasta 30, 40, 50 o 60 imágenes por segundo sobre la misma simulación. Si el equipo no llega, bajan las imágenes, no la velocidad ni el sonido |
| Gráficos | Direct3D 12, Vulkan o Direct3D 11; bilineal, Lanczos o FSR 1; resolución interna x1 o x2; 4:3 o 16:9 |
| Sonido | EchoAudio, por la salida predeterminada de Windows |
| Adventure Save | Guardados rápidos, además de las partidas de iglesia. Una actualización puede invalidar los rápidos; las de iglesia siguen valiendo |
| ZING | Opcional. Restaura las cinemáticas en tu equipo con modelos de IA, a 720p, 1080p o 4K. Es lento y pide una buena tarjeta gráfica |
| Kazing Text | Las letras del juego a la resolución de salida, con la fuente Charis SIL |
| WHACK | Editor de valores y trucos. Siempre apagados al empezar o cargar |

## Limitaciones conocidas

- No se ha comprobado de principio a fin una instalación completa desde el paquete final.
- Sin certificar frente a una PlayStation 2 real. Imagen y sonido pueden diferir de la consola.
- Probado sobre todo hasta Farebury. Mundo abierto, casino, tiendas y zonas posteriores están sin comprobar.
- Sin probar en un Windows limpio, sin herramientas de desarrollo. Si falla la recompilación, comunícalo.
- Sin probar en la ROG Ally X, en equipos antiguos, en tarjetas AMD o Intel, ni en Windows N.
- Direct3D 11 a x2 enseña un borde oscuro a la izquierda y contornos más gruesos. Usa Direct3D 12 o Vulkan.
- Los menús en francés, alemán e italiano no los ha revisado un hablante nativo.
- Al abrirse, el lanzador pregunta a GitHub si hay una versión nueva. No envía nada tuyo ni de tu disco y no descarga nada sin permiso. Instalar una actualización desde GitHub está sin probar, porque aún no hay ninguna posterior.

Usa las partidas de iglesia como principales y guarda una copia de la carpeta `partidas`.

## Comunicar un error

Abre una [incidencia](https://github.com/Isaaki87/DQ8-NativeRecomp/issues/new/choose). Di qué hacías y dónde, tu idioma, el modo y la opción gráfica, y lo que enseña **Opciones, Sistema, Información**. Si falló la recompilación, añade `config/recompilacion.log`; revísalo antes, porque lleva nombres de carpetas de tu equipo. **No adjuntes nunca** la ISO, los guardados rápidos (`.alcsave`), `aventura` ni `cinematicas`.

## Licencia

Código propio: [Apache-2.0](LICENSE), sin el logotipo, el mapa ni el icono citados arriba. Componentes y créditos: [NOTICE](NOTICE). DirectML y las bibliotecas de Visual C++ son software de Microsoft con sus propias condiciones. Cambios: [CHANGELOG](CHANGELOG.md).
