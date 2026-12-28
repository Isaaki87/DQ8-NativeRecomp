# M1b: exactitud de la memoria GS a x1

**Pregunta:** ¿deja la ruta de hardware los mismos 4 MiB de memoria GS que la referencia de CPU, en cada campo?

`alchemy_m1b` pasa cada registro por los dos a la vez y compara palabra a palabra al final de cada campo. También compara las lecturas
LOCAL→HOST. Usa el núcleo de producción (core 2), a x1, con shaders especializados de forma síncrona.

```powershell
build/bin/alchemy_m1b.exe --api d3d12 --traza cache/arranque.gs --json reports/evidencia/m1b_d3d12.json
```

## Matriz

| Eje | Valores |
|---|---|
| API | Vulkan, D3D12, D3D11 |
| Orden por píxel | Con interlock o ROV, y `--sin-orden` |
| Shaders | Especializados y `--sin-especializar` |
| Nivel de D3D11 | El de la tarjeta y 11_0 (`COREGS_HW_D3D11_LEVEL=11_0`) |
| GPU | RTX 4080 SUPER, ROG Ally X y WARP (`--adaptador "Microsoft Basic Render Driver"`) |
| Entrada | Casos sintéticos y trazas PAL de M0 |

Toda la matriz, con `--exigir-iguales`, en un JSON:

```powershell
python tools/m1b/matriz.py reports/evidencia/m1b_f6.json
```

`--rapida` hace solo las ocho trazas en las tres API, para comprobar cada cambio.

## Cómo se lee

- El programa mide. Sin `--exigir-iguales` termina con 0 aunque haya diferencias. Con 2, la medida no es válida.
- Una traza que no dibuja nada se rechaza: igualdad vacía no es igualdad.
- «Bytes a ±1» separa redondeos de cobertura distinta.
- `--inyectar` cambia un bit y tiene que verse. Se prueba en cada compilación, sin GPU.

## Qué decide

| Resultado con trazas PAL | Consecuencia, según `ALCHEMYGS_MULTI_RASTER.md` |
|---|---|
| Igual en todas las GPU | La ruta de hardware cumple el objetivo |
| Difiere | Se localiza la causa. Solo una necesidad demostrada abre la híbrida o compute |

## Resultado en F4

**Cero palabras distintas** en las ocho trazas y los seis casos sintéticos, en todos los ejes de la matriz salvo la ROG Ally X, que no se ha probado.
Datos: `reports/evidencia/m1b_f4.json`.

Dos cambios en la **referencia** lo hacen posible, y el propietario debe conocerlos:

1. **Atributos enteros.** Referencia y GPU evalúan color, niebla, Z, UV y S/T/Q con los mismos planos en coma fija (`pixel/hw_gs_exact.hpp`,
   `shaders/hw_exact.glsl`). Antes la referencia usaba coma flotante doble. La ruta antigua sigue con `--referencia-doble`.
2. **Realimentación por primitiva.** Una primitiva que lee lo que dibuja ve el destino como estaba antes de ella, no píxel a píxel.
   La regla antigua sigue con `--realimentacion-pixel`.

Los dos afectan a lo que se da por correcto: a la distancia de la referencia nueva a la antigua se le dedica un apartado en el informe F4.
A más de x1 la memoria no es exacta por definición y M1b no se aplica.

## Otras medidas con la misma herramienta

- `--censo F.jsonl` anota cada lote (M0); lo resumen `tools/m1b/censo.py` y `tools/m1b/elegibles.py`.
- `--auditoria F.jsonl` cuenta las llamadas a la API por campo, sin comparar; lo resume `tools/m1b/auditoria.py`.

La referencia de CPU es el modelo escrito de IronGS, no una consola. M1b mide coherencia entre rutas, no fidelidad a una PS2.
