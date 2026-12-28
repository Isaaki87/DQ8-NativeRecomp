# ZING: las cinemáticas, restauradas

Rehace en el equipo del usuario las 38 cinemáticas de su disco PAL, antes de jugar o mientras juega. Durante la reproducción no se ejecuta ningún modelo: solo se descodifica vídeo.
Qué contiene cada una y en qué orden se preparan, en `docs/ZING_CATALOGO.md`.

**Las restauradas y los paquetes contienen vídeo del juego. Son para uso personal: ni en Git, ni en las versiones publicadas, ni compartidos.**

## Uso

Una sola vez, para traer las bibliotecas de ONNX Runtime y DirectML de nuget.org, con su huella comprobada:

```powershell
python tools/zing/preparar.py
```

Lo que conviene tener antes de empezar una aventura, a 1080p y 16:9:

```powershell
build/bin/alchemy_zing.exe generar --calidad 1080 --aspecto 16:9 --primeras auto
```

Jugar con ellas y seguir generando con lo que sobre:

```powershell
& "build/bin/DQ8 Native Recomp.exe" jugar --elf generated/SLES_539.74.elf --iso ISO/DQVIII.iso --ventana --cinematicas 1080 --cinematicas-fondo eco
```

| Orden de `alchemy_zing` | Qué hace |
|---|---|
| `estado` | Qué hay, qué falta, cuánto ocuparía y cuánto conviene tener antes de empezar |
| `generar` | Crea lo que falte, con progreso, tiempo y espacio. Ctrl+C lo corta; la próxima vez sigue por ahí |
| `verificar [--reparar]` | Comprueba las huellas. Con `--reparar`, lo dañado se vuelve a generar |
| `exportar F.zing`, `importar F.zing` | Paquete personal para otro equipo propio |
| `gpus` | Tarjetas que puede usar |

| Opción del juego | Efecto |
|---|---|
| `--cinematicas original\|720\|1080\|2160` | Original, HD, Full HD o Ultra HD |
| `--cinematicas-fps 25\|60` | Cadencia original o interpolada. No depende de la resolución |
| `--cinematicas-fondo no\|eco\|equilibrado\|turbo` | Adaptive Cache |
| `--cinematicas-dir` | Carpeta; por defecto, `cinematicas` |

El Adventure Launcher gráfico no existe todavía. Estas opciones son las que usará.

## Cómo se restaura

1. Se lee la cinemática de la ISO, sin extraerla: MPEG-2 de 512 × 448 tapado con un XOR.
2. **AnimeSR v2** la amplía ×4 recordando la imagen anterior. Lo que sabe se olvida en cada corte de plano, y al reanudar se empieza desde el último: por eso salen los mismos bytes.
3. Se lleva al tamaño final y se devuelve el color medio del original.
4. Con `--fps 60`, **RIFE 4.26** crea las intermedias sobre la imagen ya ampliada.
5. Se guarda en H.264, en bloques de dos segundos, cada uno con su SHA-256.

No se restauran ni se tocan el audio, los subtítulos ni los menús que el juego pone encima.

### De 25 a 60 exactos

La imagen *k* a 60 está en el instante 5*k*/12 de la original. Las fracciones se repiten cada doce, con el mismo paso siempre: ni duplicados periódicos ni tirones. Una de cada doce es la original restaurada, sin interpolar.
150 imágenes a 25 son 360 a 60: los mismos 6 segundos. Entre dos planos distintos no se interpola: se mantiene la imagen anterior hasta el instante del corte.
`END` va a 30 en el disco y se queda como está.

### 4:3 y 16:9

El disco trae dos vídeos de cada cinemática con encuadres distintos, los dos de 512 × 448. El juego elige según el formato de la partida, y ZING usa el mismo que el juego esté leyendo.

| | Original | 720p | 1080p | 4K |
|---|---|---|---|---|
| Normal, a 4:3 | 512 × 448 | 960 × 720 | 1440 × 1080 | 2880 × 2160 |
| `_W`, a 16:9 | 512 × 448 | 1280 × 720 | 1920 × 1080 | 3840 × 2160 |

Cada variante tiene su nombre, su carpeta y su huella de origen, también en los paquetes. Si solo está restaurada la otra, se ve la original: nunca se estira ni se recorta una para hacer de la otra.

## Cómo se reproduce

- El juego sigue leyendo y descodificando su vídeo. **Tiempo, sonido, saltos y transiciones son los suyos**, y la partida es idéntica con y sin ZING.
- ZING compara lo que pinta el juego con el original, reconoce qué imagen es y pone la restaurada en su lugar. Así hereda los fundidos, y lo que el juego añada encima se conserva.
- Cada bloque se comprueba antes de usarlo. Si falta, está dañado o no llega a tiempo, se ve la original.
- Las imágenes se entregan al tamaño al que se van a ver.
- El vídeo se descodifica con la GPU. Si no se puede, con la CPU: a 4K y a 60 no basta en cuatro núcleos.
- Al empezar se ve la original hasta que se reconoce la primera imagen y se abre el bloque: centésimas a 1080p25, algo más de un segundo en el peor caso, 4K60.
- Es genérico en AlchemyGS: solo se añadió la posibilidad de enseñar una imagen dada. Direcciones y colocación del PAL, en `src/launch/dq8_pal.hpp`.

## ZING Adaptive Cache

`--cinematicas-fondo` arranca `alchemy_zing` como proceso aparte, sin ventana y con la prioridad más baja de CPU y GPU.

- El juego le cuenta en cada campo si va holgado, y nunca lo espera. Empieza con un 5 % de carga y sube poco a poco, hasta el 60 % del perfil como mucho.
- Se aparta si se pierde un campo, si el sonido baja, si falta memoria o si hay una cinemática en pantalla. Tras un tropiezo espera entre 3 y 60 segundos y vuelve con menos.
- Sin enchufe no genera, salvo con `--con-bateria`.
- Al cerrar el juego guarda el bloque a medias y termina. La próxima vez sigue por ahí; lo hecho no se repite.
- Sigue el formato de la partida y lo recuerda. Si cambia, termina el bloque en curso y pasa a las variantes del nuevo.
- El registro queda en `cinematicas/fondo.log`.

## Eco, Equilibrado y Turbo

La GPU descansa más o menos entre imágenes: un 35 %, un 65 % o un 100 % de ocupación, con topes de 62, 74 y 90 °C. **El modelo y el resultado son los mismos.** No se tocan la configuración de la GPU ni los permisos de administrador.
En automático: Eco con batería o acompañando; Equilibrado en el resto.

## Portable Pack

Un `.zing` lleva un manifiesto (edición PAL, huella de cada cinemática de origen, resolución, cadencia, modelo y versión de ZING) y los bloques. Puede ser parcial.
Al importar se comprueba que el origen coincide con el disco local, y se añade solo lo que falta. Un bloque roto se descarta y el resto se aprovecha. No depende de la GPU ni de la API.

## Requisitos

- **Generar:** Windows 10 o posterior y una GPU con DirectX 12, de cualquier marca. No usa CUDA ni Vulkan. Sin GPU, `--motor cpu`: funciona, pero son varios segundos por imagen.
- **Reproducir:** los descodificadores de Windows. No necesita ONNX Runtime ni los modelos.
- **ROG Ally X:** está pensado para que genere a 1080p ella sola. **No se ha probado.** Tampoco está medido su consumo.

## Pruebas

| Prueba | Qué cubre |
|---|---|
| `ctest -R zing` | Cadencia, almacén, índices falsos, vídeo y memoria compartida; sin datos del juego |
| `tests/integracion_zing.py` | Generador, cortes, daños, paquetes, variantes y formato en Adaptive Cache |
| `tests/integracion_zing_video.py` | Dentro del juego: API, escalas, modos, saltos y fallos. Con `--formato 16:9`, las panorámicas |
| `tests/integracion_zing_juego.py` | A/B de Adaptive Cache con cuatro núcleos |
| `tools/zing/comparar.py` | Capturas dentro del juego, original y restauradas, y medida del encuadre |
| `tools/zing/medir.py` | Vatios, temperatura, memoria y energía por perfil |
