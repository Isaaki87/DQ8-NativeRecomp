# Trazas GS de la edición PAL para M0

`alchemy_trace` ejecuta el ELF PAL en el **intérprete** del runtime, sin ventana y sin recompilar nada, y graba el tráfico GS en
GSSTREAM v2, el formato que leen las herramientas de IronGS. La ISO se lee en su sitio.

```powershell
python tools/trazas/extraer_elf.py
```
```powershell
build/bin/alchemy_trace.exe --elf generated/SLES_539.74.elf --iso ISO/DQVIII.iso --salida cache/arranque.gs --campos 250
```

- `--desde N` empieza en el VBlank N con una instantánea de los 4 MiB y los registros del GS.
- `--pulsar VBLANK:BOTÓN:CAMPOS` (por ejemplo `1030:cross:5`) y `--eje` programan el mando; `--guardar-estado N:F` y `--estado F` evitan repetir el camino hasta una escena.
- El reloj de la consola es fijo: dos ejecuciones iguales deben dar ficheros idénticos.

## Escenas

| Escena | Qué aporta |
|---|---|
| Campo abierto con vegetación | Geometría, alfa y niebla |
| Ciudad | Texturas y paletas |
| Combate con hechizos | Mezcla y sobredibujo |
| Menú y texto | Sprites y coordenadas UV fijas: decide la cuarentena |
| Vídeo | Subidas IPU |

Grabadas en F4, en `cache/m0/`, cada una dos veces con el mismo resultado:

| Traza | VBlank y campos | Contenido |
|---|---|---|
| `video` | 51 campos | Vídeo inicial |
| `menu` | 31 | Menú del juego |
| `primer3d` | 31 | Primera escena en tiempo real |
| `bosque` | 31 | Bosque inicial, con el héroe en control: es la muestra de campo abierto |
| `transicion` | 32240, 31 | Destello de entrada a combate |
| `combate` | 33235, 31 | Combate |
| `ciudad` | 41735, 31 | Farebury, en tiempo real |
| `campo` | 36240, 31 | **Es otro vídeo**, no campo: el VU1 no trabaja. Se conserva como segunda muestra de vídeo |

El censo de las ocho se repite idéntico en dos pasadas: `reports/evidencia/m0_f4.json`. Faltan mundo abierto, casino y tienda.

**Criterio de una traza válida:** se graba dos veces con el mismo SHA-256, y la referencia de CPU la lee entera.

## Almacenamiento y privacidad

Las trazas llevan texturas del juego. No entran en Git ni salen del equipo. Se trabaja en `cache/` y se conservan comprimidas en `captures/`, con 2 GB
como máximo.

## Límites conocidos

- La instantánea restaura 256 de las 512 posiciones de paleta del runtime y no conoce CBP0/CBP1. Una escena que dibuje con una paleta
  cargada antes del inicio y no la recargue puede diferir en el primer campo.
- `SMODE1` y `SYNCV` los escribe la BIOS. Se usan los valores del anfitrión de Tekken 5, sin contrastar con una consola PAL.
