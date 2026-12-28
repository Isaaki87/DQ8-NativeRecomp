# Kazing Text

Las letras del juego, dibujadas con una fuente libre a la resolución de la ventana, aunque AlchemyGS trabaje a x1. Encendido por defecto con GPU.

```
alchemy jugar ... --ventana --textos original   # lo apaga; hd es lo que viene por defecto
```

`Graphics::hd_text` es el mismo ajuste para Adventure Launcher. Sin GPU no actúa, y pedir `hd` es un error. Se elige al arrancar.

## Qué cambia y qué no

Cambia solo el dibujo de cada letra. El texto, el espaciado, los saltos de línea, el ritmo al que aparece, el color, la sombra, el halo y las
transparencias son los del juego: cada letra se dibuja en el mismo rectángulo y con el mismo color que la original.
La partida es la misma. Con y sin Kazing Text, todas las partes de la máquina dan la misma huella salvo la memoria gráfica, donde las letras ya no están.

| Con letras HD | Siguen siendo el dibujo original |
|---|---|
| Diálogos, menús, inventario, equipo, tiendas, iglesia, diarios, teclado del nombre, mensajes y listas de combate | Rótulos que son imágenes: pestañas «Buy» y «Sell», cifras de PV y PM, números de daño, títulos de las ventanas de ayuda, «Now loading…» |
| Los cinco idiomas: inglés, francés, español, alemán e italiano | Subtítulos y créditos de las cinemáticas |
| | Iconos y los símbolos ☆ ★ ♪ ♫ ○ ● △ ▲ ▽ ▼ □ ■, que se amplían del original |

Una letra que otro dibujo tapa a medias vuelve al original mientras dure. Se ve, por ejemplo, en la que toca la flecha de «continuar».

## Cómo funciona

El juego escribe cada letra como un rectángulo recortado de una textura de 512 × 256 con 175 letras. Hay dos, una normal y una más gruesa.

1. **AlchemyGS aparta esos rectángulos** en vez de dibujarlos (`core2_held_sprites.hpp`). Reconoce la hoja por su forma: 23 columnas de 22 × 26, y las letras con tilde iguales por debajo a las que no la llevan. No hay direcciones del juego ni huellas de sus texturas.
2. **Los sigue.** Si el juego copia la pantalla a otro búfer, van con ella. Si una ventana los tapa, desaparecen. Si un velo los oscurece, se oscurecen igual. Ante cualquier otra cosa, el juego recupera su dibujo original, en su orden.
3. **Los dibuja al presentar**, sobre la imagen ya ampliada, en el mismo paso de cómputo que ZoomScaler. Por eso no dependen de la escala interna ni del filtro.
4. **La letra se ajusta a la original** (`src/text/kazing_text.cpp`): altura, anchura, línea de base y cantidad de tinta se miden en la hoja del juego.

Las letras dibujadas se guardan en una caché de 16 MB como mucho.

Con `--textos original`, nada de esto se ejecuta.

## Por qué no FreeType

Se valoró y no hace falta. Solo se necesitan los contornos de 175 letras y su cobertura. El *hinting*, que es lo difícil de FreeType, no se quiere:
movería las letras de donde las pone el juego. `src/text/outline_font.cpp` lo resuelve en 191 líneas, sin dependencias.
Si algún día el lanzador necesita escrituras complejas o ligaduras, habrá que volver a valorarlo.

## La fuente

**Charis SIL Regular 6.101**, elegida por el propietario el 2026-12-27 tras ver las comparativas. Va dentro del programa: no usa las fuentes de Windows ni de Linux.

Diferencia con la original, a la resolución de la consola (0 a 255, menos es mejor):

| Fuente | Diálogo | Teclado | Anchura necesaria | Dispersión de la anchura | Minúscula / mayúscula |
|---|---:|---:|---:|---:|---:|
| *Original* | – | – | – | – | 0,77 |
| **Charis SIL** | **7,09** | **6,51** | 72 % | 7 % | 0,72 |
| Gentium Plus | 8,28 | 7,47 | 73 % | 7 % | 0,74 |
| DejaVu Serif | 8,88 | 8,03 | 68 % | 9 % | 0,71 |
| Alegreya Sans | 11,20 | 10,39 | 77 % | 9 % | 0,73 |
| Andika | 13,06 | 10,82 | 75 % | 8 % | 0,70 |

- **Formas:** la original tiene remates gruesos y rectos y poco contraste. Charis, pensada para leerse a baja resolución, es la que más se acerca.
- **Alegreya Sans y Andika** no tienen remates: cambian el carácter del texto.
- **Gentium Plus** es la segunda. Más caligráfica y más fina.
- **Anchura:** la letra del juego es estrecha. Todas hay que estrecharlas; con Charis, casi lo mismo en todas las letras.
- **Idiomas:** las cinco cubren todas las letras. A ninguna se le pide un símbolo que no tenga: se usa el original.

**Licencia:** SIL Open Font License 1.1. Permite incluirla en un programa y distribuirla, también si es de pago. No permite venderla sola. El fichero va sin modificar.
Si se modificara, no podría llamarse «Charis» ni «SIL». Hay que acompañarla de `OFL.txt`.

## Para Adventure Launcher

El lanzador no existe todavía. Esto es lo que encontrará hecho:

- `alchemy_text` es una biblioteca sin dependencias del motor gráfico. `OutlineFont` da el contorno de cualquier letra; `cover` lo dibuja a cualquier tamaño, con el grosor que se pida.
- La fuente está en `external/charis-sil`, con su licencia.

Modos de juego, con los nombres que debe usar el lanzador (propietario, 2026-12-28):

| Opción | En pantalla | Selector de FPS objetivo |
|---|---|---|
| `--modo original` | Modo original | Deshabilitado |
| `--modo pc --fps N` | Modo mejorado (*Enhanced Mode*) | 30, 40, 50 o 60; 60 por defecto |

Lenguaje visual de los menús originales, medido en imágenes a 1440 × 1080 con el dibujo original. Son colores en pantalla (RGB), aproximados:

| Elemento | Medida |
|---|---|
| Ventana azul (diálogos, listas) | Fondo de azul noche casi opaco, de (30, 36, 50) a (18, 24, 34), con grano de tela. La escena se adivina detrás |
| Su borde | Una línea azul grisácea clara, (150, 172, 186), de unos 8 píxeles, con los cantos difuminados y un filo oscuro fuera. Esquinas rectas |
| Texto sobre azul | Gris claro (180, 178, 174), con sombra negra abajo a la derecha y halo tenue |
| Avisos del sistema | Amarillo (243, 243, 60) |
| Ventana de pergamino (objetos, tiendas) | Fondo (189, 161, 113) con vetas y bordes rotos sobre verde (72, 97, 45). Texto marrón oscuro, (65, 49, 31), sin sombra |
| Fila elegida en pergamino | Banda (201, 167, 108), más clara, con corchetes naranjas |
| Cuadro de ayuda | Marrón (134, 105, 71), esquinas redondeadas |
| Subventana | Marrón rojizo (147, 108, 73), con líneas claras entre filas |
| Cursor | Una daga que apunta a la derecha, a la izquierda de la fila. Dorada en la ventana activa, gris en las de detrás |
| Ventanas de detrás | Se oscurecen; la activa queda clara |

El lanzador debe dibujar esos elementos de nuevo. **Las texturas del juego no se pueden distribuir.**

## Pruebas

- `kazing_text_test`: letras de los cinco idiomas, reconocimiento de la hoja, altura de las letras a varias resoluciones, caché, y qué pasa al tapar, copiar, oscurecer o leer las letras. Sin datos del juego.
- `ALCHEMY_TEXTOS_INFORME=1` anota al salir cuántas letras se han apartado, copiado, devuelto y borrado.
- `ALCHEMY_TEXTOS_FUENTE=fichero.ttf` prueba otra fuente.
- En el laboratorio: `alchemy_lab --textos hd`, y `--idioma 1..5` para el idioma de la consola.
