# Reconocimiento de Dragon Quest VIII PAL

Leyenda: **[V]** verificado aquí sobre el disco · **[R]** lo afirma la referencia externa, sin reproducir · **[H]** hipótesis.
Los datos se regeneran con `python -I tools/recon/iso_recon.py ISO/DQVIII.iso --hash-iso --json reports/reconocimiento_pal.json`.
Las direcciones de la sección 4 salen de leer el desensamblado con Capstone 5.0.7; ese paso no está automatizado.

## 1. Identidad

| Dato | Valor |
|---|---|
| Serial, revisión y modo | **SLES-53974**, VER 1.00, VMODE PAL [V] |
| Volumen | 1.985.840 sectores, fechado el 2006-02-06 [V] |
| ISO local | 4.067.328.000 bytes, SHA-256 `721c9e6a…0860a` [V] |
| ELF `SLES_539.74` | 3.016.352 bytes, SHA-256 `7e9dc0e8…3a22` [V] |

La ISO tiene 160 sectores más de los que declara su volumen: 327.680 bytes, todos cero. Sin ellos, su SHA-256 es
`dc26eef7…b701d`, **idéntico al volcado PAL que publica DQ8-Recompiled**. El ELF y los cinco overlays también coinciden [V].

## 2. Disco

| Zona | Contenido [V] |
|---|---|
| `DATA.DAT` + `DATA.HD6` | 10.631 entradas, 1,89 GB: mapas, eventos, personajes, efectos, música, menús |
| `DATA2.DAT` + `DATA2.HD6` | 4.139 entradas, 749 MB: voz y pistas en streaming |
| `MOVIE` | 38 vídeos `.MVI`, 1,36 GB. 17 tienen variante `_W` (panorámica, por el nombre [H]) |
| `BIN` | 5 overlays de código |
| `MODULES` | 19 ficheros: `IOPRP300.IMG` y 18 IRX |
| `DMYDATA` | 51 MB de relleno, por el nombre y el inicio del contenido [H] |

**Índice HD6** descifrado [V]: cabecera de 13 enteros, fragmentos de texto, nombres comprimidos y entradas de 64 bits
(nombre 18 bits, sector 22, tamaño/16 en 24). Comprobado: ningún solape, nada fuera del contenedor y todos los nombres legibles.

**Vídeo:** los `.MVI` no contienen cabeceras MPEG en claro en su primer MiB y su entropía es de 7,98 bits por byte [V]. Están
cifrados, codificados o comprimidos de otra forma [H]. El ELF enlaza `libipu`, así que la salida pasaría por la IPU [H].

## 3. Código

| | |
|---|---|
| Compilador | Metrowerks MIPS C 2.4.1.01; biblioteca Sony 3.0.0 [V] |
| Residente | `0x100000`–`0x3DD3E4` aprox., con datos intercalados; entrada `0x100008`; sin símbolos [V] |
| Overlays `MWo3` | TITLE, MENU, SHOP, CASINO, BATTLE. **Todos cargan en `0x45EC80`** [V] |
| Overlay ausente | El ELF nombra `VIEWER.BIN`, que no está en el disco PAL [V] |
| Recuento bruto | 10.311 `jr ra`, 50.341 `jal`, 1.303 `jalr`, 1.084 `jr` por registro, 22.767 COP1, 1.748 COP2, 1.908 MMI [V] |
| VU0 en micromodo | 2 candidatos a `vcallms` [V]. El COP2 del EE domina [H] |
| Microprogramas VU | Cuatro regiones, `0x38DA94`–`0x39CD70`, unos 61 KB; ninguna en overlays [V] |

El recuento recorre también datos: sirve para comparar magnitudes, no como censo exacto. No se ha comprobado si `DATA.DAT` lleva
microcódigo dentro de sus modelos.

## 4. Tiempo y vídeo

Es el resultado más importante para los 60 FPS. Todo es [V] por lectura de código, **sin ejecutarlo**.

- **Contador de campos** en `gp-0x6FB8`; lo lee `0x15F510`.
- **Espera** en `0x143830`: no se dibuja hasta que han pasado `intervalo` campos desde el anterior. El intervalo está en `+0x24`.
- **Delta** en `0x142170`: el tiempo transcurrido, en campos, se recorta a **[intervalo, 2 × intervalo]**.
- **Intervalo:** 2 por defecto. `0x144370` lo cambia: tres llamadas ponen 1 y cuatro ponen 2.
- **Modo de vídeo** en `0x145460`: 19 entradas con salidas NTSC, PAL y 480p (`0x50`), de 512 o 640 píxeles de ancho.
- **Arranque:** pide el modo **17**, PAL entrelazado de 512×448. Antes, `0x15FCDC` hace un reinicio breve del GS en NTSC.

Consecuencias:

1. Con 50 campos por segundo, intervalo 2 son **25 FPS** e intervalo 1 son **50 FPS**. La referencia americana usa 2 en el campo y 1
   en los menús [R]; el reparto PAL por pantallas está por medir.
2. La simulación usa un delta variable, pero su **mínimo es un campo**. A 60 imágenes por segundo reales harían falta 50/60 = 0,833
   campos por imagen, que el recorte impide hoy.
3. Pasar el juego a 60 campos sin tocar el delta lo aceleraría un 20 % en todo lo que avance por campo [H].
4. La referencia avisa de una constante de animación de paso fijo que ignora el delta [R]. Hay que buscar su equivalente PAL y otras.
5. El código 480p existe. No se sabe si funciona en PAL ni si el juego llega a pedirlo.

## 5. Audio

La cadena usa los módulos del propio disco [V]: `LIBSD`, `SDRDRV` 4.0.1, el secuenciador y sintetizador de Sony (`MODHSYN`, `MODMIDI`,
`MODMSIN`, `SK*`), `PCMPLAY` 1.2.1 y `CDVDSTM`.

| Recurso | Formato |
|---|---|
| Música y efectos | 1.145 `.snd`; el examinado trae secuencia (`.sq`) y banco (`.hd`) con marcas `IECS` [V] |
| Voz | 4.072 `.mwv`, ADPCM `0x0555`, mono, **32.000 Hz** [V] |
| Pistas en streaming | 66 `.mwv` estéreo a 48.000 Hz y un WAV PCM estéreo a 48.000 Hz [V] |

`0x0555` no lo reconoce `LIBSD`, así que lo más probable es que **el EE descodifique la voz** y la entregue por `PCMPLAY` [H]. Encaja con lo que
dice la referencia: la alimentación ocurre en cada fotograma [R].

## 6. Dificultades de recompilación, por prioridad

1. **Cinco overlays en la misma dirección.** Hace falta despacho por overlay residente, no solo por dirección.
2. **Fronteras de función.** Sin símbolos y con datos intercalados. La referencia sufrió bloqueos en combate por huecos en su mapa, y
   compilaciones de una hora por tomar datos como código [R].
3. **Voz ligada al fotograma** (sección 5).
4. **Delta con mínimo de un campo** y posibles pasos fijos (sección 4).
5. **Microprogramas VU1**: principal coste de CPU en la referencia [R].
6. **Contenedor `.MVI`** sin identificar.
7. **Saltos indirectos:** 1.084 `jr` por registro y 1.303 `jalr` que resolver o despachar.
