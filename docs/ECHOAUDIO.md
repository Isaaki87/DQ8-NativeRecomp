# EchoAudio

Lleva a la tarjeta de sonido lo que genera la SPU2. Suena solo con `--ventana` y a la velocidad del juego.

| Opción | Efecto |
|---|---|
| `--volumen 0..100` | Volumen general |
| `--latencia-audio MS` | Cola entre el juego y la tarjeta, de 40 a 300; por defecto, 60 |
| `--sin-sonido` | No abre la tarjeta |
| `--grabar-audio F.wav` | Lo que genera la SPU2, muestra a muestra. Vale también sin ventana |
| `--grabar-salida F.wav` | Lo que se entrega a la tarjeta, sin el volumen |
| `--medir-audio F` | Una línea por segundo; se resume con `tools/audio/sesion.py` |

Las grabaciones contienen música del juego: no se publican.

## Cómo funciona

1. La SPU2 genera 960 muestras por campo, 48 000 por segundo de consola. Las cuenta el reloj del juego, no el del equipo.
2. El hilo que simula las deja en una cola y sigue. **Nunca espera al sonido.**
3. El hilo de la tarjeta (WASAPI compartido, por eventos) coge las que necesita. Los dos relojes no van igual, así que remuestrea lo justo para que la
   cola se quede en su sitio: menos del 0,1 %. Si no hay nada que corregir, las muestras pasan intactas.
4. Si la cola se vacía, el sonido se apaga en 5 ms, espera a rellenarse y vuelve igual. Si se llena de más, tira lo atrasado. Todo se cuenta.
5. Si la tarjeta desaparece o cambia la predeterminada, abre la nueva. Sin ninguna, descarta el sonido al mismo ritmo.

`src/audio/echo` no toca el sistema y se prueba con relojes inventados. `src/audio/device` es la parte de Windows.

## Qué reproduce la SPU2 del runtime

- 48 voces ADPCM con interpolación gaussiana de 4 puntos, envolventes, barridos de volumen, reverberación y la entrada por DMA.
- **No emula** el generador de ruido ni la modulación de tono entre voces. El juego no los ha usado en ninguna escena probada. `no_emulado` lo
  avisa al terminar: distinto de 0 significa que el sonido de esa sesión no es fiel.
- `cortes_del_juego` cuenta las muestras en las que el juego no llegó a tiempo de rellenar su música. Debe ser 0.

## Cómo suena DQ8 PAL

| Sonido | En el disco | Camino |
|---|---|---|
| Música orquestal | `DATA2.DAT`, `wav\bgm\*.mwv`, ADPCM de Level-5 a 48 kHz estéreo | El juego la descodifica y la envía por DMA |
| Voces | `DATA2.DAT`, `*.mwv`, mono a 32 kHz | El juego las lleva a 48 kHz sin interpolar y las mezcla con la música |
| Vídeos | `MOVIE/*.MVI`, MPEG-2 con PCM estéreo, tapado con un XOR | Igual que la música |
| Efectos y música secuenciada | `DATA.DAT`, `*.snd` | Voces de la SPU2 |

Las voces van un 0,0244 % más lentas que las originales: el juego trunca el paso de 32 a 48 kHz a 12 bits. Es así también en la consola.

## Comprobar contra el disco

```powershell
build/bin/alchemy_lab.exe --elf generated/SLES_539.74.elf --iso ISO/DQVIII.iso --cpu avx2 --sin-dibujo 1 --parar 7000 --audio cache/a.wav --lecturas cache/a.txt
```

```powershell
python tools/audio/comparar.py cache/a.wav cache/a.txt cache/a.json
```

El comparador descodifica cada pista por su cuenta (`tools/audio/mwv.cpp`, `tools/audio/video.py`) y la busca en la captura. Con
`PS2_SPU2_MUTE=voices` se callan las voces de la SPU2 y queda solo lo que llega por DMA: así la comparación es muestra a muestra.

Para la distancia entre imagen y sonido en los vídeos, `tools/audio/sincronia.py`.

## Límites

- En los vídeos la imagen y el sonido empiezan a 40 ms uno de otro, antes de contar la cola de EchoAudio, unos 80 ms. Hasta F7.1 eran unos 300 ms por un defecto del
  runtime: la dirección del DMA no avanzaba y el juego creía tener más sonido pendiente. Corregido en F8, sin compensaciones. Sin una PS2 no se sabe si los 40 ms son exactos.

- La referencia es el disco y la documentación del hardware. **No hay grabación de una PS2** con la que comparar.
- La interpolación y las envolventes son las documentadas para la primera PlayStation. Que la SPU2 sea igual es una hipótesis.
- Un estado hecho antes de F5 no sirve: ha cambiado el runtime.
