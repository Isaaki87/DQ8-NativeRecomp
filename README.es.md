# DQ8 Native Recomp

[English](README.md) · **Español**

*Dragon Quest VIII de PlayStation 2, edición europea PAL, recompilado estáticamente para ejecutarse de forma nativa en tu PC.*

**[Descargar la v0.0.2](https://github.com/Isaaki87/DQ8-NativeRecomp/releases/tag/v0.0.2)** · [Novedades](#novedades-de-la-v002) · [Instalar](#instalación) · [Limitaciones](#estado-y-limitaciones) · [Comunicar un problema](https://github.com/Isaaki87/DQ8-NativeRecomp/issues/new/choose)

<a href="https://recomplauncher.com"><picture><source media="(prefers-color-scheme: dark)" srcset="https://recomplauncher.com/assets/press/launcher/badge-light.svg"><img alt="Consíguelo en RecompLauncher" src="https://recomplauncher.com/assets/press/launcher/badge-dark.svg" height="48"></picture></a>

> **Experimental.** La versión 0.0.2 ha pasado una certificación reducida, en un solo equipo. No se ha probado en un Windows recién instalado. Cuenta con encontrar fallos.
>
> **No incluye el juego.** Necesitas tu propia copia legítima de la edición europea PAL, SLES-53974.

![Menú principal de Adventure Launcher](docs/img/launcher-menu.jpg)

## Novedades de la v0.0.2

**[Descargar el ZIP](https://github.com/Isaaki87/DQ8-NativeRecomp/releases/download/v0.0.2/DQ8-NativeRecomp-v0.0.2-Windows-x64.zip)** (131 MB) · [Notas de la versión](https://github.com/Isaaki87/DQ8-NativeRecomp/releases/tag/v0.0.2) · [Todos los cambios](CHANGELOG.md)

- **Imagen corregida.** El **sol** se dibuja bien y lo tapa lo que tiene delante. Las **sombras, la vegetación y el desenfoque** ya no muestran rayas, halos ni parpadeos. También se han corregido los contornos y el borde oscuro de Direct3D 11 a x2.
- **Cambia los gráficos mientras juegas.** Desde el menú de pausa: interfaz gráfica (Direct3D 12, Vulkan o Direct3D 11), resolución interna, escalador, VSync, textos HD, modo y límite de imágenes. La aventura sigue en el mismo instante, sin reiniciar. Si los ajustes nuevos no funcionan en tu equipo, vuelven los anteriores.
- **Inversión de cámara en tercera persona.** Horizontal y vertical, por separado y apagadas por defecto. El juego original solo la ofrece en primera persona.
- **Sombreadores preparados por adelantado.** Los *shaders* se crean antes de jugar, con su progreso a la vista y la opción de empezar ya. Después hay menos tirones.
- **Enhanced Mode** enseña más imágenes reales cuando hay sol o sombras en pantalla, con la misma partida y el mismo sonido.
- **Integración con [RecompLauncher](https://recomplauncher.com).** El paquete incluye lo que esa aplicación necesita para instalar y abrir el juego. **Todavía falta validarla dentro de la propia aplicación.**
- **Actualizaciones más seguras.** Se conservan partidas, ajustes, cinemáticas preparadas, logotipo, mapa y los temas que hayas añadido.

Probado en un solo equipo, con una RTX 4080 SUPER. Sigue siendo una versión experimental: consulta sus [limitaciones](#estado-y-limitaciones).

**¿Vienes de la v0.0.1?** Elige **Actualizaciones** en el lanzador. Hay que recompilar la aventura una vez desde tu disco; las partidas de iglesia y los guardados rápidos se conservan.

## Contenido

- [Novedades de la v0.0.2](#novedades-de-la-v002)
- [¿Qué es DQ8 Native Recomp?](#qué-es-dq8-native-recomp)
- [La edición europea PAL](#la-edición-europea-pal)
- [Original Mode y Enhanced Mode](#original-mode-y-enhanced-mode)
- [Las tecnologías de Operación Alchemy](#las-tecnologías-de-operación-alchemy)
- [Galería](#galería)
- [Filosofía](#filosofía)
- [Requisitos](#requisitos) · [Instalación](#instalación) · [Estado y limitaciones](#estado-y-limitaciones)
- [Comunicar un problema](#comunicar-un-problema)
- [Créditos y aviso legal](#créditos-y-aviso-legal)

## ¿Qué es DQ8 Native Recomp?

Un proyecto independiente, hecho por aficionados, que convierte la versión de PlayStation 2 de Dragon Quest VIII en un programa nativo de Windows mediante **recompilación estática**. Su desarrollo se conoce internamente como *Operación Alchemy*.

El juego se compiló para los procesadores de PlayStation 2, y un PC no puede ejecutar ese código directamente. Este proyecto lee el programa de tu disco, lo traduce a C++ y compila ese C++ para tu propio procesador. El resultado funciona sobre un **runtime especializado** que ocupa el lugar de la consola a su alrededor: memoria, transferencias, tiempos, gráficos, sonido, disco y mandos.

```mermaid
flowchart TB
    A["Tu imagen del disco PAL<br>(se lee donde está)"] --> B["Traductores<br>EE y VU1 a C++"]
    B --> C["Clang<br>en tu PC"]
    C --> D["Biblioteca nativa<br>para tu procesador"]
    D --> E["El juego"]
    F["Runtime, AlchemyGS,<br>EchoAudio"] --> E
```

**El código del juego se genera en tu PC y se queda allí.** Ni este repositorio ni la descarga lo contienen.

### Qué está recompilado y qué no

| Parte de la consola | Cómo funciona aquí |
|---|---|
| **EE**, el procesador principal | Nativo. Se traducen por adelantado 667 783 instrucciones del programa principal y 111 986 de sus cinco *overlays*. Una rutina de arranque, que el juego copia a otra zona de la memoria, se interpreta |
| **VU0**, como parte del código del EE (*modo macro*) | Nativo, dentro del código del EE |
| **VU0**, su propio microprograma | Interpretado. Es un único programa pequeño, de 112 instrucciones |
| **VU1**, geometría e iluminación | Nativo. Se reconstruyen 119 programas desde tu disco. Cualquier otro pasa al intérprete |
| **IOP**, el procesador de entrada y salida | Interpretado. Ejecuta los módulos del disco; las bibliotecas del sistema que usan están reescritas en C++ |
| **Llamadas al sistema del EE** | Reescritas en C++ (emulación de alto nivel) |
| **GS**, los gráficos | Reproducido en tu tarjeta gráfica por AlchemyGS |
| **SPU2**, el sonido | Reproducido por software; EchoAudio lo lleva a la salida |

### ¿En qué se diferencia de la emulación?

Un emulador de uso general reproduce una consola y ejecuta muchos juegos, traduciendo o interpretando cada uno mientras se juega. Aquí el grueso de un juego concreto se traduce **una sola vez, antes de jugar**, y se compila con toda la optimización de un compilador moderno. El runtime que lo rodea solo tiene que servir a este juego.

La frontera no es absoluta. Como enseña la tabla, algunas partes siguen interpretándose, y el hardware que rodea a los procesadores se reproduce como lo haría un emulador. Antes de entrar en un *overlay*, el runtime comprueba que el código en memoria es el que tradujo; si no lo es, usa el intérprete.

En las pruebas del proyecto, el código nativo y el intérprete llegan exactamente al mismo estado de la máquina. Los dos comparten la aritmética de coma flotante, así que esto demuestra que la traducción es coherente, **no** que sea igual a una PlayStation 2 real.

## La edición europea PAL

El proyecto se ha construido específicamente sobre la **edición europea PAL, SLES-53974**. No es una adaptación de un trabajo sobre la americana, y ninguna otra edición funciona.

- **Cinco idiomas en un disco:** español, inglés, francés, alemán e italiano.
- **Idioma automático:** el lanzador sigue el de Windows entre esos cinco y usa el inglés con cualquier otro. Se puede cambiar en Opciones.
- **La experiencia europea, tal como era:** sus textos, sus voces, sus imágenes en 4:3 y 16:9 y su ritmo de 50 campos por segundo.

Es parte de la identidad del proyecto. Para muchos jugadores europeos, este disco *era* el juego: el que hablaba su idioma. Las ediciones PAL suelen tratarse como una variante lenta que conviene cambiar por la americana. Aquí la PAL es la referencia, no un obstáculo. Se respetan sus tiempos, y la fluidez se añade por encima, sin cambiar el juego que hay debajo.

![El mismo diálogo en francés, español, alemán e italiano](docs/img/kazing-languages.jpg)
*La misma frase en francés, español, alemán e italiano. A la izquierda, las letras originales; a la derecha, Kazing Text. Resolución interna x1.*

## Original Mode y Enhanced Mode

En español, el programa los llama *Modo original* y *Modo mejorado*. Los dos ejecutan **la misma aventura**. Lo que cambia es cuántas imágenes ves.

| | Original Mode (por defecto) | Enhanced Mode (experimental) |
|---|---|---|
| Imágenes | Las que hace el juego: 25 por segundo en 3D y 50 en su menú principal | Hasta un objetivo de 30, 40, 50 o 60 por segundo |
| Simulación, combate, física y scripts | Ritmo PAL | El mismo |
| Sonido | Ritmo PAL | El mismo |
| Si el equipo no llega | – | Se renuncia primero a imágenes, para proteger la velocidad y el sonido |

### Original Mode

Conserva la cadencia y el comportamiento de la consola, con una presentación más limpia. El juego ya dibuja imágenes completas de 512 líneas y después las mezcla para suavizar el parpadeo de un televisor; el proyecto enseña la imagen completa, **progresiva**, sin esa mezcla. La resolución interna, el escalado y las letras se pueden mejorar sin que la simulación se entere.

### Enhanced Mode

Añade imágenes entre las del juego:

1. El juego entrega la lista de dibujo completa de cada imagen antes de que haya que enseñarla.
2. Alchemy Cadence empareja esa lista con la anterior: cámara, objetos y huesos.
3. Para cada instante nuevo calcula sus posiciones intermedias **antes del renderizado**.
4. **La escena entera se dibuja de nuevo**, con la geometría del propio juego, en el VU1 y en la tarjeta gráfica.

Por eso **no acelera el juego**: sigue tomando sus decisiones 25 o 50 veces por segundo. Y **no es generación de imágenes con IA**: no se mezclan píxeles ni interviene ninguna red neuronal. En cuatro escenas grabadas, la memoria, el sonido y las lecturas del disco fueron idénticos con y sin él.

![Cuatro imágenes seguidas de un combate en Enhanced Mode](docs/img/enhanced-frames.jpg)
*Cuatro imágenes seguidas de un mismo ataque, en Enhanced Mode a 60.*

**Limitaciones conocidas de Enhanced Mode**

- Los menús, los vídeos y las pantallas de carga conservan su propio ritmo.
- El texto, los números y los efectos nuevos siguen cambiando 25 veces por segundo.
- Los movimientos muy rápidos van en línea recta entre dos imágenes del juego. Los golpes veloces del combate son su parte menos fiel.
- Dos objetos con la misma geometría que se crucen muy cerca podrían intercambiarse durante una imagen. No se ha visto.
- Se ha medido en cuatro escenas 3D y la introducción, en un solo equipo. Mundo abierto, magias grandes, tiendas y casino están sin probar.

## Las tecnologías de Operación Alchemy

### AlchemyGS Core

**El motor gráfico.** Reproduce el Graphics Synthesizer, el chip gráfico de PlayStation 2, en una tarjeta gráfica moderna. Deriva de IronGS, CoreGS y GT4Recomp, con amplios cambios para este juego.

- **DirectX 11, DirectX 12 y Vulkan**, con un solo núcleo y las mismas reglas para los tres.
- Renderizado **progresivo**.
- Resolución interna **x1 o x2**.
- La interfaz, la resolución y el escalador se pueden **cambiar mientras juegas**.
- **Sombreadores preparados antes de jugar.** En Direct3D 12, los conocidos vienen ya compilados.
- A x1, la memoria gráfica coincide exactamente con la referencia del proyecto en las escenas de prueba grabadas, con las tres interfaces. Esa referencia no se ha comparado con una consola real.

*Para el jugador:* una imagen coherente elijas la interfaz que elijas, y una carga moderada. El máximo es x2 por diseño, porque de la calidad de salida se ocupa ZoomScaler.

### Alchemy Cadence

**Relojes separados para el juego y la imagen.** La simulación, el sonido, las imágenes y la presentación llevan cada uno su tiempo, y la información solo va de la simulación a la imagen. Es la base de Enhanced Mode.

*Para el jugador:* la pantalla nunca marca la velocidad del juego. Si una imagen no va a llegar a tiempo, se renuncia a ella.

### Multi-SIMD

**Código compilado para tu procesador.** El juego recompilado puede usar uno de tres conjuntos de instrucciones, según el procesador que se detecte:

| Variante | Se usa cuando |
|---|---|
| **AVX2** | El procesador y Windows la admiten |
| **SSE4.1** | No hay AVX2 |
| **SSE2** | Es la base de cualquier procesador x86 de 64 bits |

Las tres dan el mismo estado de la máquina en las pruebas del proyecto. Por eso las instrucciones FMA **no se usan, a propósito**: redondean de otra forma y romperían esa igualdad.

*Para el jugador:* el diseño contempla varias generaciones de procesadores. No es una promesa de compatibilidad: los antiguos no se han probado, y en el equipo de pruebas las tres variantes rindieron casi igual.

### ZoomScaler

**Resolución interna y resolución de salida, por separado.** Multiplicar la resolución interna es la forma cara de conseguir nitidez. ZoomScaler toma la imagen interna, modesta, y la escala con cuidado al tamaño de tu pantalla, hasta 4K, conservando sus proporciones.

- **Bilinear**, suave y ligero.
- **Lanczos**, el de por defecto.
- **FSR 1**, de AMD.

*Para el jugador:* buena imagen en una pantalla grande sin obligar a la tarjeta gráfica a dibujar toda la escena 3D a ese tamaño.

![Opciones gráficas](docs/img/launcher-graphics.jpg)

### EchoAudio

**El sonido original, con una salida independiente.** El runtime genera las 48 000 muestras por segundo del juego con el reloj del propio juego. EchoAudio las lleva a tu tarjeta de sonido, cuyo reloj nunca es exactamente igual, y corrige la diferencia con un remuestreo mínimo, por debajo del 0,1 % en la práctica.

- El juego **nunca espera al sonido**.
- Si falta sonido, se apaga y vuelve con suavidad en lugar de chasquear. Si el dispositivo desaparece o cambia, está preparado para abrir el nuevo; quitar un dispositivo en plena partida está sin probar.

*Para el jugador:* la música, las voces y los efectos originales de tu disco. El sonido se ha comparado con los datos del disco, no con la grabación de una consola.

### ZING — Cinematic Restoration

**Restauración opcional de las cinemáticas, en tu propio PC, con inteligencia artificial.** El disco guarda sus vídeos a 512 × 448. ZING los rehace a **720p, 1080p o 4K**, con su cadencia original o hasta **60 imágenes por segundo**.

![Detalle del prólogo, original y restaurado](docs/img/zing-comparison.jpg)
*Detalle del prólogo dentro del juego. A la izquierda, original, capturado a 720p y ampliado para igualar el tamaño; a la derecha, ZING a 1080p. Los subtítulos los dibuja el juego y no se restauran.*

| Parte | Qué hace |
|---|---|
| **Restauración** | El modelo AnimeSR v2 amplía y limpia cada imagen. Después se recupera el color medio del original |
| **ZING Motion** | El modelo RIFE 4.26 crea las imágenes intermedias para llegar a 60. La duración no cambia, y no se interpola entre dos planos distintos |
| **ZING Eco** | Deja descansar a la tarjeta gráfica entre imágenes: menos potencia y calor, y más tiempo. El resultado es el mismo. Baja la potencia, no la energía total |
| **ZING Adaptive Cache** | Prepara cinemáticas mientras juegas, en un proceso aparte de la prioridad más baja. Se aparta si el juego necesita el equipo |
| **ZING Portable Pack** | Exporta lo que hayas preparado a un fichero personal, para otro dispositivo tuyo |

- **Progresivo y reanudable.** El trabajo se guarda en bloques de dos segundos, cada uno verificado. Puedes parar cuando quieras y seguir después; lo que falte se ve en su forma original.
- **Prepara en un PC potente y juega en otro sitio.** Reproducir las cinemáticas restauradas no ejecuta ningún modelo: solo descodifica vídeo. Al importar un paquete se comprueba que corresponde a tu propio disco.
- **Manda el juego.** El ritmo, el sonido, los saltos y los subtítulos son los suyos. ZING reconoce cada imagen y la sustituye; ante cualquier duda, ves la original.

**No se distribuyen cinemáticas, ni originales ni restauradas.** Los paquetes contienen vídeo del juego y son solo para uso personal.

*Conviene saber:* la opción recomendada es 1080p, porque a 4K se gana poco detalle. En follaje con mucho movimiento la mejora es pequeña, y el modelo puede convertir las hojas en trazos. El generador se ha validado con cuatro secuencias, no con los 38 vídeos, y su velocidad solo se ha medido en una RTX 4080 SUPER.

### KAZING — HD Text Restoration

**Las letras del juego, redibujadas a la resolución de tu pantalla, incluso con resolución interna x1.** El juego dibuja cada letra como un pequeño rectángulo recortado de una imagen. AlchemyGS reconoce esos rectángulos, los aparta y los vuelve a dibujar después del escalado, con la fuente libre Charis SIL.

![Combate con texto original y en HD](docs/img/kazing-combat.jpg)
*A la izquierda, original; a la derecha, Kazing Text. Las dos con resolución interna x1.*

Solo cambia la forma de cada letra. Las palabras, las posiciones, los saltos de línea, los colores, las sombras, las transparencias y el ritmo al que aparece el texto son los del juego.

*No cubre* los rótulos que son imágenes, como las cifras de PV y PM, los números de daño y algunos títulos, ni los subtítulos y créditos de las cinemáticas. Ante cualquier duda vuelve el dibujo original. Viene encendido y se puede apagar.

### Adventure Launcher

**Todo en una ventana:** instalación, recompilación, ajustes, partidas, menú de pausa, cinemáticas y actualizaciones, en los cinco idiomas del disco, con mando, teclado o ratón.

![Recompilando el juego](docs/img/launcher-recompile.jpg)

**No tienes que instalar herramientas de desarrollo.** El paquete lleva sus propios traductores y su compilador, y no usa nada más de tu sistema. El lanzador reconoce tu disco, explica qué ocurre si es de otra edición o está dañado, y recompila el juego. Puedes cancelar y seguir después.

**El menú de pausa cambia los gráficos al momento** y lleva la inversión de cámara. La primera vez con otra interfaz u otra resolución interna, preparar sus sombreadores puede tardar un par de minutos; se puede saltar la espera.

**[RecompLauncher](https://recomplauncher.com).** El paquete lleva su `recomplauncher.json`, para que esa aplicación pueda preparar y abrir el juego. La validación dentro de la aplicación sigue pendiente. Detalles: [RecompLauncher](docs/RECOMPLAUNCHER.md).

### Adventure Save

**Partidas de iglesia y guardados rápidos, juntos.** Las partidas del propio juego funcionan como siempre. Adventure Save añade capturas completas del estado de la aventura, hechas desde el menú de pausa.

Su regla principal es que **un guardado rápido nunca debe poner en peligro una partida de iglesia posterior**. Si la tarjeta de memoria ha cambiado desde entonces, el guardado rápido se rechaza, sin forzarlo, y el lanzador lo explica y ofrece la partida de iglesia.

*Conviene saber:* los guardados rápidos de la v0.0.1 siguen valiendo en la v0.0.2, pero una actualización futura puede invalidarlos. Las partidas de iglesia siguen valiendo, así que úsalas como principales.

### WHACK

**Trucos opcionales, integrados en el menú de pausa y apagados por defecto.** Oro, fichas de casino, experiencia y puntos de habilidad; HP y MP infinitos, tensión máxima, enemigos de un golpe, multiplicadores de experiencia y oro, y sin encuentros aleatorios. Se apagan siempre al empezar o cargar, y las partidas que tocan quedan señaladas como modificadas.

### SageClean y SageTest

La disciplina interna del proyecto, no algo que use el jugador.

- **SageClean** es una herramienta que audita la carpeta del proyecto: límites de tamaño, duplicados y datos del juego donde no deben estar. Solo informa; nunca borra.
- **SageTest** es la validación del proyecto contra una referencia congelada. Ese trabajo lo hacen las [pruebas](tests) y los comparadores de [tools](tools): código nativo frente a intérprete, memoria gráfica frente a su referencia y sonido frente al disco.

## Galería

Capturas reales del proyecto. Las del juego proceden de versiones de desarrollo; las del lanzador, de la v0.0.1. La v0.0.2 conserva el mismo diseño.

| Exploración | Farebury |
|---|---|
| ![El héroe en el primer bosque](docs/img/game-forest.jpg) | ![El grupo tras la puerta de Farebury](docs/img/game-farebury.jpg) |
| *Primer bosque. Resolución interna x2, mostrada a 4:3* | *Entrada de Farebury. Resolución interna x2, mostrada a 4:3* |

| Combate | Cinemática restaurada |
|---|---|
| ![Yangus en combate](docs/img/game-combat.jpg) | ![Una imagen del prólogo restaurada por ZING](docs/img/zing-frame.jpg) |
| *Resolución interna x1, con Kazing Text* | *Prólogo, ZING a 1080p* |

| Menú de pausa | Trucos |
|---|---|
| ![Menú de pausa](docs/img/launcher-pause.jpg) | ![Trucos de WHACK](docs/img/launcher-cheats.jpg) |

| Opciones generales | Opciones de cinemáticas |
|---|---|
| ![Opciones generales](docs/img/launcher-general.jpg) | ![Opciones de cinemáticas](docs/img/launcher-cutscenes.jpg) |

## Filosofía

Operación Alchemy se apoya en cuatro pilares:

1. **Fidelidad al juego original.** La lógica, la física, las animaciones, los scripts y el sonido salen de tu disco. Las mejoras se aplican alrededor del juego y, ante la duda, manda el original.
2. **Una experiencia moderna.** Instalar, jugar, pausar y configurar en una ventana, en tu idioma y en una pantalla actual.
3. **Rendimiento y eficiencia.** Una buena imagen debe salir de gastar bien los recursos, no de gastar más.
4. **Preservación de la edición europea PAL.** Con sus idiomas, su ritmo y su identidad.

## Requisitos

- Tu propia copia de la **edición europea PAL, SLES-53974**, en un fichero ISO.
- Windows 10 u 11 de 64 bits, con procesador x86-64.
- Una tarjeta gráfica con Direct3D 11, Direct3D 12 o Vulkan. Para *crear* cinemáticas restauradas, una con DirectX 12.
- Alrededor de 1,5 GB libres. Las cinemáticas restauradas piden más: unos 2 GB, según una estimación, para todas las de un formato de imagen a 1080p.

**No se conocen los requisitos mínimos.** Cuatro núcleos es el objetivo de diseño, no un mínimo certificado.

## Instalación

1. Descarga [DQ8-NativeRecomp-v0.0.2-Windows-x64.zip](https://github.com/Isaaki87/DQ8-NativeRecomp/releases/download/v0.0.2/DQ8-NativeRecomp-v0.0.2-Windows-x64.zip) desde [la página de la versión](https://github.com/Isaaki87/DQ8-NativeRecomp/releases/tag/v0.0.2). Si quieres, compruébalo con su fichero `.sha256`: `Get-FileHash fichero.zip` en PowerShell.
2. Descomprime todo en una carpeta donde puedas escribir, no en `Archivos de programa`.
3. Abre `DQ8 Native Recomp.exe`. El programa no está firmado y Windows puede avisarte.
4. Elige tu ISO, o cópiala antes en la carpeta `ISO`. Se lee donde está: ni se copia ni se cambia.
5. Elige **Recompilar juego**. Tardó alrededor de un minuto en el equipo de pruebas y tardará más en uno modesto. Solo hace falta una vez.
6. Elige **Nueva aventura**.

Start, o Esc, abre el menú de pausa.

Conviene conocer el [aviso legal](#créditos-y-aviso-legal) antes de abrir el programa. También está en **Créditos, Información legal**.

**Actualizaciones.** Al abrirse, el lanzador pregunta a GitHub si hay una versión nueva. No envía nada tuyo ni de tu disco y no descarga nada sin tu permiso.

**Tus ficheros.** No compartas las carpetas `aventura`, `cinematicas` ni `partidas`: contienen material hecho a partir de tu disco. Guarda una copia de `partidas`: ahí están tus partidas.

## Estado y limitaciones

### Implementado en la v0.0.2

Recompilación nativa en tu PC, los dos modos, las tres interfaces gráficas, x1 y x2, ajustes gráficos que cambian jugando, sombreadores preparados por adelantado, inversión de cámara en primera y tercera persona, ZoomScaler, EchoAudio, ZING, Kazing Text, Adventure Launcher, Adventure Save, WHACK, las actualizaciones y la integración con RecompLauncher, pendiente de validar.

### Hardware

| | Estado |
|---|---|
| Ryzen 7 5700X3D, RTX 4080 SUPER, Windows 11 | **Probado.** El único equipo medido |
| ROG Ally X | **Sin certificar.** Esta versión no se ha ejecutado en ella. Es la referencia de eficiencia del proyecto |
| Tarjetas gráficas AMD e Intel | Sin probar con esta versión |
| Procesadores y tarjetas gráficas antiguos | Sin probar. Las tarjetas sin acceso ordenado a los píxeles, como Polaris o Kepler, no están soportadas |
| Windows limpio, sin herramientas de desarrollo, y Windows N | Sin probar |

### Limitaciones conocidas

- Ha pasado una **certificación reducida**. La batería final completa se detuvo con 283 de 289 pruebas pasadas: una agotó su tiempo y pasó al repetirla sola, y cinco no llegaron a ejecutarse.
- Una instalación completa desde el ZIP terminó y se pudo jugar en el equipo de pruebas, con el paquete anterior al definitivo. El definitivo se comprobó actualizando a él la v0.0.1, hasta el menú principal.
- Sin certificar frente a una PlayStation 2 real. Imagen y sonido pueden diferir de la consola.
- Solo se han probado las primeras horas, sobre todo hasta Farebury. Zonas lejanas, mazmorras, magias grandes, tiendas más allá de Farebury y el casino están sin comprobar, igual que las sesiones de una hora.
- Al actualizar hay que recompilar la aventura una vez.
- La primera vez con otra interfaz u otra resolución interna, preparar los sombreadores puede tardar un par de minutos.
- La inversión de cámara no se ha probado con un mando físico.
- RecompLauncher no se ha probado en la propia aplicación.
- Un borde rojizo en el pelo del héroe, probablemente propio de la textura original.
- La luna no se ha visto en las escenas probadas. No se sabe si debería aparecer en ellas.
- Si la tarjeta gráfica falla durante la partida, la sesión termina con un error.
- Los menús del lanzador en francés, alemán e italiano no los ha revisado un hablante nativo.
- Actualizar desde la v0.0.1 publicada se ha probado con este mismo paquete servido en el equipo de pruebas, todavía no descargándolo de GitHub con el lanzador.

### Objetivos futuros

Sin promesas ni fechas:

- Certificar una instalación limpia, más hardware y la ROG Ally X.
- Completar la validación con RecompLauncher.
- Comprobar el resto de la aventura.
- Comparar imagen y sonido con una consola real.
- Conservar los guardados rápidos entre actualizaciones.
- Restaurar más elementos de la interfaz, además del texto.

## Comunicar un problema

Abre una [incidencia](https://github.com/Isaaki87/DQ8-NativeRecomp/issues/new/choose). Di qué hacías y dónde, tu idioma, el modo y la opción gráfica, y lo que enseña **Opciones, Sistema, Información**. Si falló la recompilación, añade `config/recompilacion.log`; revísalo antes, porque lleva nombres de carpetas de tu equipo.

**No adjuntes nunca** la ISO, los guardados rápidos (`.alcsave`) ni las carpetas `aventura` o `cinematicas`.

## Para desarrolladores

[Compilar](docs/COMPILAR.md) · [RecompLauncher](docs/RECOMPLAUNCHER.md) · [Recompilación](docs/RECOMPILACION.md) · [Cadence](docs/CADENCIA_60.md) · [Relojes](docs/RELOJES.md) · [EchoAudio](docs/ECHOAUDIO.md) · [ZING](docs/ZING.md) · [Kazing Text](docs/KAZING_TEXT.md) · [Adventure Save](docs/ADVENTURE_SAVE.md) · [WHACK](docs/WHACK.md) · [Procedencia del código](docs/PROCEDENCIA.md)

Algunos de estos documentos citan informes internos que no están publicados.

## Créditos y aviso legal

### Aviso legal

Es un proyecto independiente y no oficial, hecho por aficionados. **No** es un producto oficial, y no está afiliado a Square Enix, Level-5, Armor Project, Bird Studio ni Sony Interactive Entertainment, ni respaldado por ellas. Dragon Quest y sus elementos originales pertenecen a sus titulares.

**No incluye el juego**: ni imagen del disco, ni código traducido, ni música, texturas del juego o vídeos. Necesitas tu propia copia legítima de la edición europea PAL para PlayStation 2. El proyecto no ayuda a conseguirla y no respalda la piratería. Ni la ISO ni ningún dato sobre ella salen de tu equipo.

El logotipo, el mapa y el icono que enseña el lanzador en el paquete y en las capturas no son obra del proyecto. Pertenecen a sus titulares, se usan sin su respaldo y la licencia del proyecto **no** los cubre. Tampoco cubre las imágenes del juego que aparecen en las capturas de esta página. Si tienes los derechos y quieres que se retire algo, abre una incidencia.

### Sobre el trabajo de otros

| Proyecto | Para qué se usa | Licencia |
|---|---|---|
| [PS2 Web Recomp](https://github.com/snuri00/ps2-web-recomp), de Samir Nuri | Base del runtime y de los traductores | MIT |
| CoreGS y GT4Recomp, de João Alano y colaboradores, a través de IronGS | Base de AlchemyGS | Apache-2.0; versiones anteriores, MIT |
| Play!, de Jean-Philip Desjardins | Tablas de MPEG-2 | BSD 2-Clause |
| AMD FidelityFX FSR 1 | Un filtro de ZoomScaler | MIT |
| [AnimeSR v2](https://github.com/TencentARC/AnimeSR), THL A29 Limited (Tencent) | Restauración de cinemáticas | Apache-2.0 |
| [RIFE 4.26](https://github.com/hzwer/Practical-RIFE), de hzwer | Imágenes intermedias de las cinemáticas | MIT |
| ONNX Runtime y DirectML, de Microsoft | Ejecutar esos modelos | MIT; condiciones de Microsoft |
| Clang y LLD, LLVM Project | Compilar el juego en tu PC | Apache-2.0 con excepciones de LLVM |
| [Charis SIL](https://software.sil.org/charis), SIL International | Letras | OFL 1.1 |
| stb_image, xxHash | Imágenes y sumas de comprobación | MIT o dominio público; BSD 2-Clause |
| Runtime de Visual C++ 2022, de Microsoft | Lo necesita ONNX Runtime | Condiciones de Microsoft |
| DirectX Shader Compiler, de Microsoft | Los sombreadores de Direct3D 12 | Condiciones de Microsoft |

Parte de lo que se sabe del sonido de la consola viene de la documentación **psx-spx**. El autor del runtime declara que consultó PCSX2, Play! y ps2sdk para saber cómo se comporta la consola.

### Licencia

Código y documentación propios: [Apache-2.0](LICENSE), sin el logotipo, el mapa, el icono ni las imágenes del juego citados arriba. Atribuciones completas: [NOTICE](NOTICE). DirectML y el runtime de Visual C++ son software de Microsoft con sus propias condiciones. El paquete lleva todas las licencias en su carpeta `licencias`. Cambios: [CHANGELOG](CHANGELOG.md).
