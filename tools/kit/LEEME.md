# Kit privado para la ROG Ally X

**Privado: no lo compartas.** `DQ8 Native Recomp.exe` contiene código traducido de tu copia del juego, y las trazas llevan texturas suyas.
No es una versión compatible con la Ally X: sirve para comprobar si lo es. No se ha probado en ella.

**Si tenías el kit de F6, deja de usarlo**: podía congelarse mientras jugabas. Este lleva la corrección. Guarda aparte tus carpetas `resultados` y
`partidas` antes de sustituirlo.

## Preparar

1. Copia esta carpeta a la Ally X.
2. Para medir la exactitud, la carpeta `trazas` ya debe tener ficheros `.gs`. Si falta, copia `cache/m0` del proyecto y llámala `trazas`.
3. Para jugar, pon tu ISO en `ISO\DQVIII.iso` y `generated\SLES_539.74.elf` del proyecto junto a `DQ8 Native Recomp.exe`.

Si Windows avisa de que falta `MSVCP140.dll`, instala el paquete de Visual C++ 2015-2022 x64 desde la web de Microsoft.

## Medir

```powershell
powershell -ExecutionPolicy Bypass -File medir.ps1
```

Debe decir «sin diferencias» en los seis casos. Si uno falla, no lo repitas: guarda la carpeta `resultados`.

```powershell
powershell -ExecutionPolicy Bypass -File medir.ps1 -Jugar
```

Eso es el **Modo original**: la fluidez de PlayStation 2. El **Modo PC** enseña más imágenes por segundo sin cambiar el ritmo de la aventura, con el
límite que elijas (30, 40, 50 o 60):

```powershell
powershell -ExecutionPolicy Bypass -File medir.ps1 -Jugar -Modo pc -Fps 60
```

La primera vez se crea una partida; después se abre el título, para seguir la que tengas.

**Qué probar**, unos diez minutos cada uno, y anotando el modo de potencia y los vatios:

| | Enchufada | Con batería |
|---|---|---|
| Modo original | sí | sí |
| Modo PC a 60 | sí | sí |
| Modo PC a 40 | si puedes | sí: es el candidato a gastar menos |

A 40 imágenes conviene fijar la pantalla a 120 Hz: cada imagen dura entonces tres refrescos justos.
En Modo PC, si el equipo no llega, deben bajar las imágenes y **nunca** el ritmo del juego ni el sonido. Apunta si notas lo contrario, si algún
objeto aparece un instante donde no debe, y si los mandos responden igual en los dos modos.
Se puede probar otra API o escala: `-Api d3d12 -Escala 2`.

**Sonido.** Escucha con los altavoces y, si puedes, con auriculares: música, voces, combate y el vídeo largo del principio. Apunta la hora de
cualquier corte, chasquido o desfase entre imagen y sonido. Si hay cortes, repite con más cola: `-Latencia 100`. Prueba también a conectar o quitar
los auriculares mientras juegas: el sonido debe seguir por la salida nueva en un segundo o dos.

## Después

Trae la carpeta `resultados` a este proyecto. No contiene imágenes ni datos del juego.
