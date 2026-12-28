# Código del proyecto

Ya existen, con F1 y F2:

| Carpeta | Responsabilidad |
|---|---|
| `memcard` | Imagen de tarjeta, `.psu`, importar y exportar |
| `save` | Contenedor y ranuras de Adventure Save. No conoce el juego ni el runtime |
| `launch` | Configuración tipada y piloto de menús. Las direcciones PAL, solo en `dq8_pal.cpp` |
| `session` | Une lo anterior con el runtime |
| `util` | Ficheros, SHA-256 y cerrojo de perfil |

Reparto previsto para el resto:

| Carpeta | Responsabilidad | No puede depender de |
|---|---|---|
| `sim` | EE, VU, núcleo, overlays, reloj del juego | `render`, `audio`, `host` |
| `alchemygs` | Núcleo GS, rutas de rasterización y backends | `sim`, `audio` |
| `echoaudio` | IOP, SPU2 y salida de sonido | `render` |
| `zoomscaler` | Escalado de la imagen final | `sim` |
| `host` | Ventana, entrada, ritmo de presentación | — |
