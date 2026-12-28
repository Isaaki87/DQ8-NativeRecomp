# Mapa de dependencias temporales, PAL SLES-53974

Direcciones del ELF PAL. Se rehace con `python tools/nativo/mapa_tiempo.py`; los usos completos están en `reports/evidencia/mapa_tiempo_f7.json`.
**M** es medido con el juego en marcha, **L** es leído en el código y **H** es hipótesis.

## 1. Cómo mide el tiempo el juego

```
VBlank 50 Hz ─► contador 0x3E02B8 ─► espera a que pasen `intervalo` campos (0x143830) ─► una vuelta del bucle principal (0x1684A0)
                                                                                         ├─ lógica, animación, física, cámara
                                                                                         └─ lista de dibujo entera; se ve 40 ms después
SPU2 48 kHz ─► música, voces y efectos, por su cuenta
Disco + PCM ─► vídeos
```

| Reloj | Dónde | Qué es |
|---|---|---|
| **Intervalo** | `*(*(0x3E0298)+0x270)+0x24` | Campos por imagen: 2 son 25 por segundo, 1 son 50. Entero. **M** |
| Contador de VBlank | `0x3E02B8` | Lo sube la interrupción (`0x15F530`). **L** |
| Tiempo medido | `+0xF10` del mismo objeto | Campos reales desde la última imagen, entre 1 y 2 intervalos. **Lo lee un solo sitio**, el bucle principal. **L** |
| Paso por imagen | `0x167A00` devuelve 1,0 o 0,5; `0x167A50`, el entero | Lo que usa el código que sí se adapta. **L** |
| Constante PAL | 1,2 en `0x3DF42C` y `0x3DF538` | 30/25: corrige a 25 lo que se diseñó para 30. **No cambia con el intervalo.** **L** |

**Consecuencia:** el juego no simula según el tiempo real, sino por pasos de imagen. Si una imagen tarda más, la aventura se ralentiza.

## 2. Qué escenas van a 25 y a 50 (M)

| 25 por segundo | 50 por segundo | Sin medir |
|---|---|---|
| Título, campo, ciudad, combate, diálogos, mapa, récords | **Menú principal** (objetos, magia, atributos) | Tiendas: el código también fija 50 (`0x3897B8`, **L**). Casino y mundo abierto |

## 3. Qué pasa con cada sistema al doblar los pasos

Ensayo: se fuerza el intervalo a 1 con el mismo estado y el mismo mando. Lo que usa el intervalo conserva la velocidad; lo que usa un paso fijo se duplica.

| Sistema | Origen del paso | A 50 pasos por segundo |
|---|---|---|
| Movimiento del héroe | Intervalo (`0x183B80`) | **Igual**: 32,1 y 31,9 unidades por segundo. **M** |
| Cámara | Intervalo (`0x2667C0`) | Se adapta. **L** |
| Física y colisión | Una comprobación por paso | El doble de comprobaciones (**L**). El recorrido sale casi igual, no idéntico (**M**); que sea por otros contactos es **H** |
| **Animaciones** | **1,2 fijo** hacia `0x1FD7E0`; 212 llamadas con constantes propias a `0x1419A0` | **El doble de rápido**: 24 unidades en 40 campos pasan a 48. **M** |
| **Combate** | Animaciones y contadores por imagen | **Se adelanta**: 40 campos tras el primer golpe. A los 180 ya pide las órdenes del turno siguiente, y el original aún está atacando. **M** |
| **Azar** | Una tirada por paso (`0x132D38`, 139 usos) | **El doble** por segundo en ciudad, bosque y diálogo; otra secuencia en combate. **M** |
| Texto | Intervalo entero | La letra sale al mismo ritmo, pero la escena que lo rodea se adelanta. **M** |
| Partículas y efectos | Constantes por imagen | Se aceleran con el combate. Por separado no se han medido: **H** |
| Escenas en tiempo real | Animaciones y contadores | Se adelantan; suenan 36 voces donde había 28. **M** |
| Vídeos | Disco y PCM | La secuencia de arranque cambia de instante. El vídeo por dentro no se ha separado. **M**, parcial |
| Música y voces | SPU2 | Van por su reloj; la acción se adelanta y el sonido ya no es el mismo. **M** |

## 4. Por qué no hay un ajuste sencillo a 60

1. El intervalo es entero: 60 pediría 0,833 campos.
2. Las animaciones llevan su paso escrito en **135 funciones** del ejecutable y de cinco overlays. Habría que cambiarlas una a una.
3. Aunque se cambiaran todas, el azar y las colisiones se evalúan por paso. Más pasos dan **otra partida**.

Por eso la simulación se queda como está y lo que pasa a 60 es la imagen: [CADENCIA_60.md](CADENCIA_60.md).
