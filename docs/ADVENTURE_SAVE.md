# Adventure Save

Estados completos de la máquina, aparte del guardado del juego. No cambia sus reglas, no toca los santuarios y no llama a su sistema de guardado.

```
alchemy jugar ... --guardar-estado 900:1      # en el VBlank 900, a la ranura 1
alchemy jugar ... --reanudar 1                # empieza desde la ranura 1
alchemy jugar ... --suspender-al-salir        # guarda la ranura «suspension» al terminar
alchemy estado listar partidas/ana
```

Ranuras por perfil en `partidas/<perfil>/estados/`: `1` a `99`, `rapido` y `suspension`. Las numeradas no se sobrescriben sin
`--sobrescribir-estados`. Las otras dos conservan la copia anterior.

## Regla de la tarjeta

**Un estado solo se carga si la tarjeta es idéntica a la que había al capturarlo.** Si no, se rechaza antes de tocar la máquina, y no hay opción para forzarlo.

El motivo está medido. El juego restaurado recuerda la FAT y la lista de diarios de entonces. Con el cargador heredado, sin esta regla:

1. Se capturó un estado con la lista de diarios abierta y el diario 2 libre.
2. El juego guardó una partida en el diario 2.
3. Se restauró el estado. El juego seguía mostrando «2: Unused», y al guardar **sobrescribió el diario 2 sin avisar**. Se perdieron además 100 352 bytes en la FAT.

Simular que se saca y se mete la tarjeta obligaría a releer la FAT, pero no corrige una lista ya mostrada. Por eso no basta.
Consecuencia: tras guardar en un santuario, los estados anteriores de ese perfil dejan de poder cargarse. Los ficheros no se borran.

Tampoco se captura ni se restaura mientras el juego escribe en la tarjeta: se espera a que termine.

## Formato

| Parte | Contenido |
|---|---|
| Cabecera | `ALCHSAVE`, versión de formato, serie, región, huella del runtime, versión de serialización, SHA-256 del ELF, huella de la tarjeta, VBlank, relojes, perfil, tamaños y XXH3-128 del estado |
| Sello | XXH3-128 de la cabecera |
| Cuerpo | Bloques de 1 MB en formato de bloque LZ4, con compresor propio |

Todo se comprueba antes de restaurar: identidad, tarjeta, tamaños e integridad. El XXH3 detecta daños, no manipulación deliberada.
La escritura es atómica. La huella del runtime es la de sus fuentes: **cualquier cambio en el runtime invalida los estados anteriores**.
Desde F3 incluye el motor: `+interprete` o `+ee-<huella del código generado>`. Un estado de un motor no se carga en el otro, aunque las
pruebas diferenciales den la misma máquina. Las variantes SSE2, SSE4.1 y AVX2 sí comparten estados.

**Desde F4:**

- La identidad añade `+vu1-<huella>` si el VU1 va traducido y `+gs-hw1` si dibuja la GPU. Vulkan, D3D12, D3D11, los hilos y la escala comparten estados; la GPU y el dibujo por software, no.
- Un estado hecho a x2 se reanuda a x1. Lo ya dibujado conserva los restos de la otra escala hasta que el juego lo repinta.
- Tarjeta y estados se fuerzan al disco antes y después de renombrar (riesgo R7). Matar el proceso no deja ningún fichero dañado; un corte de corriente real no se ha probado.

**Desde F5:**

- Versión 12: cada voz de la SPU2 guarda sus tres últimas muestras. Al reanudar, el sonido sigue muestra a muestra igual que sin interrumpir.
- Se comprime y se escribe en otro hilo. El juego se detiene unos 20 ms, no 110, y el sonido no se corta. La tarjeta se compara al capturar.
- Cargar un estado vacía la cola de sonido: hay un corte breve, con apagado y encendido suaves.
- Cerrar la ventana espera a que el juego acabe de guardar. Si tras 30 s la tarjeta sigue a medias, se conserva la anterior como `tarjeta.ps2.anterior`.
- Si la GPU falla, no se guarda ningún estado más: la sesión termina con error.
- Los estados de F4 no se cargan en F5: ha cambiado el runtime. **Las partidas de la tarjeta no se ven afectadas.**

## Auditoría del sistema heredado

| Requisito | Estado heredado | Ahora |
|---|---|---|
| CPU, VU, IOP, GS, SPU2, DMA, temporizadores, eventos, SIF y ficheros abiertos | Incluidos | Igual |
| Punteros CBP de la CLUT, fin del DMA de SIF, versión de LOADFILE, asentamiento de `STATX` | **Fuera del estado** | Añadidos, versión 11 |
| Relleno sin inicializar en 14 estructuras | Dos máquinas iguales podían dar ficheros distintos, con restos de memoria del anfitrión | A cero al guardar, en el serializador |
| Pausa segura | Correcta por fichero | También en memoria, `request_checkpoint` |
| Captura dentro de una interrupción o llamada del IOP | Falla | Se reintenta en el campo siguiente |
| Contenido de la tarjeta | No figura; se podía cargar con otra | Huella obligatoria |
| Compresión, integridad, identidad, escritura atómica | No existen | Contenedor |

La interfaz heredada por ficheros sigue existiendo para el laboratorio. `alchemy_trace --estado` ya no puede escribir en la tarjeta.

## Sin certificar

Probado con la GPU activa: reanudar en 3D en otro proceso, con las tres API y con 1, 2 y 3 hilos, da la misma máquina que la sesión seguida (`tests/integracion_f4.py`).
Combate y ciudad se han reanudado en el laboratorio y siguen jugándose, sin comparación punto por punto con el lanzador.
Faltan mundo abierto y la carga rápida durante el juego. No hay tecla de guardado rápido en la ventana.
