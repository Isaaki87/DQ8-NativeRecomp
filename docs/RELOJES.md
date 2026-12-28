# Relojes independientes

Código: `src/clock/relojes.hpp`. Prueba: `tests/clock/relojes_test.cpp`.

| Reloj | Ritmo | Quién lo mueve | Si se retrasa |
|---|---|---|---|
| Simulación | 50 campos/s exactos | Tiempo monótono del anfitrión | Recupera hasta 5 campos; el resto se descarta y se cuenta |
| Presentación | El de la pantalla; 60 Hz como objetivo | VSync | Repite la última imagen. La simulación no se entera |
| Audio | El de la tarjeta, 48 kHz nominales | El dispositivo | Remuestreo corregido un 0,5 % como máximo (`docs/ECHOAUDIO.md`) |

## Reglas

1. La simulación no espera ni a la presentación ni al audio.
2. Las imágenes pasan por un buzón de tres huecos. Publicar y recoger nunca bloquean.
3. 50 campos en una pantalla de 60 Hz repiten una imagen de cada seis. Es correcto y no acelera el juego. Con pantalla de
   50 Hz o VRR no hace falta repetir.
4. 60 FPS de simulación: `simulation_rate(60)` no devuelve ritmo mientras `kSimulation60Certified` sea `false`, y eso se
   comprueba al compilar. No hay opción que lo salte.
5. Los relojes no leen la hora: la reciben. Por eso las pruebas son deterministas.

## Sin hacer

La presentación está conectada desde F4 (`docs/VENTANA.md`). El audio, desde F5. El runtime cuenta campos de
`294912000 / 50` ciclos, y por eso el ritmo es 50 exactos y no el de la señal PAL real.
En la práctica la corrección de tono queda por debajo del 0,1 %, menos de dos centésimas de semitono. No se ha validado de oído.
