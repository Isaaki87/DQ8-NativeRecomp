# Changelog / Cambios

## 0.0.2 — experimental (pre-release, 2026-12-31)

**English**

*Confirmed improvements, tested on Windows 11 with an RTX 4080 SUPER*

- Picture: the sun is drawn properly and hidden by what stands in front of it. Shadows, blur and leaves no longer show stripes, halos or flicker. This was wrong in 0.0.1.
- Graphics settings change while you play: backend, internal resolution, scaler, VSync, HD text, mode and picture limit. Your adventure goes on from the same instant. If they do not work on your computer, the previous ones come back.
- Camera: horizontal and vertical inversion, separate and off by default, also in third person. The original game only offers it in first person.
- Shaders are prepared before playing, with progress and the option to start right away. Fewer stutters afterwards.
- Enhanced Mode: more real pictures where the sun or shadows are on screen, with the same game and sound.
- Direct3D 12 uses specialised shaders. Those known come already compiled; Microsoft's DirectX Shader Compiler is included for the rest.
- Support for [RecompLauncher](https://recomplauncher.com): `recomplauncher.json`, `preparar`, `--jugar` and `--iso`. Not tried in the application itself.
- Updating keeps the themes you have added, besides saves, settings, cutscenes, logo and map.
- Fixed: the keyboard help had two keys swapped, and the shader cache went to another folder when the path had accents or ñ.

*Known limitations*

- After updating, the adventure has to be recompiled once from your disc. Church saves and quick saves are kept.
- The first time with a new backend or internal resolution, preparing the shaders can take a couple of minutes.
- Not checked with this version: AMD graphics, handhelds, a freshly installed Windows and a physical controller for the camera inversion.
- Only the first hours of the game have been tested. Distant areas, dungeons, large spells, shops and the casino have not.
- A reddish edge on the hero's hair, probably part of the original texture.
- The moon has not been seen in the scenes tested. It is not known whether it should appear in them.

*Postponed*

- Internal resolution x3 and steps between x1 and x2: they work in the engine, but only from the command line for now.
- New scaler, antialiasing and sharpness, more cutscene information, folders in English and full validation with RecompLauncher.
- 60 pictures at 1080p and x2 on handhelds with 17 W or less.

**Español**

*Mejoras confirmadas, probadas en Windows 11 con una RTX 4080 SUPER*

- Imagen: el sol se dibuja bien y lo tapa lo que tiene delante. Las sombras, el desenfoque y las hojas ya no muestran rayas, halos ni parpadeos. En la 0.0.1 se veían mal.
- Los ajustes gráficos cambian mientras juegas: motor gráfico, resolución interna, escalador, VSync, textos HD, modo y límite de imágenes. La aventura sigue en el mismo instante. Si no funcionan en tu equipo, vuelven los anteriores.
- Cámara: inversión horizontal y vertical, por separado y apagadas por defecto, también en tercera persona. El juego original solo la ofrece en primera.
- Los sombreadores se preparan antes de jugar, con su progreso y la opción de empezar ya. Después hay menos tirones.
- Modo mejorado: más imágenes reales cuando hay sol o sombras en pantalla, con la misma partida y el mismo sonido.
- Direct3D 12 usa sombreadores especializados. Los conocidos vienen compilados; para los demás se incluye el DirectX Shader Compiler de Microsoft.
- Compatible con [RecompLauncher](https://recomplauncher.com): `recomplauncher.json`, `preparar`, `--jugar` y `--iso`. Sin probar en la propia aplicación.
- Actualizar conserva los temas que hayas añadido, además de partidas, ajustes, cinemáticas, logotipo y mapa.
- Corregido: la ayuda del teclado tenía dos teclas cambiadas, y la caché de sombreadores acababa en otra carpeta si la ruta llevaba acentos o ñ.

*Limitaciones conocidas*

- Al actualizar hay que recompilar la aventura una vez desde tu disco. Las partidas de iglesia y los guardados rápidos se conservan.
- La primera vez con otro motor gráfico u otra resolución interna, preparar los sombreadores puede tardar un par de minutos.
- Sin comprobar con esta versión: gráficas AMD, consolas portátiles, un Windows recién instalado y un mando físico con la cámara invertida.
- Solo se han probado las primeras horas de juego. Faltan zonas lejanas, mazmorras, magias grandes, tiendas y el casino.
- Un borde rojizo en el pelo del héroe, probablemente propio de la textura original.
- La luna no se ha visto en las escenas probadas. No se sabe si debería aparecer en ellas.

*Aplazado*

- Resolución interna x3 y pasos entre x1 y x2: funcionan en el motor, pero de momento solo por línea de órdenes.
- Escalador nuevo, suavizado y nitidez, más información de las cinemáticas, carpetas en inglés y validación completa con RecompLauncher.
- 60 imágenes a 1080p y x2 en consolas portátiles con 17 W o menos.

## 0.0.1 — experimental

First public version, 2026-12-28, as a pre-release. / Primera versión pública, 2026-12-28, como pre-release.

**English**

- Adventure Launcher: installation, menu, pause, saves, options and credits in one window, in Spanish, English, French, German and Italian.
- Alchemy Builder: recompiles the game on your PC from your own European disc. Nothing else to install.
- Original mode, with the pace and picture rate of the console, and Enhanced Mode, with up to 30, 40, 50 or 60 pictures per second.
  Game speed, physics and sound are the same in both.
- Direct3D 12, Vulkan and Direct3D 11. Bilinear, Lanczos or FSR 1 scaling. Internal resolution x1 or x2.
- EchoAudio: sound output that never slows the game down.
- Adventure Save: quick saves that are refused, never forced, if they could harm a later church save.
- ZING: restores the cutscenes on your PC, optionally, at 720p, 1080p or 4K.
- Kazing Text: the game's lettering redrawn at output resolution with a free font.
- WHACK: value editor and seven cheats, off by default.

**Español**

- Adventure Launcher: instalación, menú, pausa, partidas, opciones y créditos en una ventana, en español, inglés, francés, alemán e italiano.
- Alchemy Builder: recompila el juego en tu equipo a partir de tu disco europeo. No hay que instalar nada más.
- Modo original, con el ritmo y las imágenes de la consola, y Modo mejorado, con hasta 30, 40, 50 o 60 imágenes por segundo.
  La velocidad, la física y el sonido son los mismos en los dos.
- Direct3D 12, Vulkan y Direct3D 11. Escalado bilineal, Lanczos o FSR 1. Resolución interna x1 o x2.
- EchoAudio: la salida de sonido nunca frena el juego.
- Adventure Save: guardados rápidos que se rechazan, sin poder forzarlos, si pueden dañar una partida de iglesia posterior.
- ZING: restaura las cinemáticas en tu equipo, si quieres, a 720p, 1080p o 4K.
- Kazing Text: las letras del juego, redibujadas a la resolución de salida con una fuente libre.
- WHACK: editor de valores y siete trucos, apagados por defecto.
