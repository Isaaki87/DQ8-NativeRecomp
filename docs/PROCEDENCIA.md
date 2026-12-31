# Procedencia del código importado

| Carpeta | Origen | Commit de origen | Licencia | Historial |
|---|---|---|---|---|
| `external/irongs` | IronGS, rama `f2-legado`, derivado de CoreGS y GT4Recomp | `cebcbeb55d48a9c01a1950ed859a8e61752a81c8` | Apache-2.0; tramo anterior MIT (`NOTICE`) | Completo, 114 commits con sus hashes |
| `external/ps2rt` | `github.com/snuri00/ps2-web-recomp` (base `36006f7`) y 44 commits propios, rama `v020-modos` | `a46b9f6e367dacc456af3378810307623b44b52c` | MIT; tablas IPU BSD-2-Clause (`runtime/src/ipu/NOTICE`) | Reescrito sin dos vídeos; equivalencias en `external/ps2rt-historial.tsv` |
| `src/simd`, `tests/simd`, `tools/isa_gate.py` | Tekken 5 Native Recomp | `7fe26692a966ddf75237df7df6e7ae080d76244b` | Apache-2.0 | Ficheros sueltos, un commit |

| `external/onnxruntime` | Paquetes de nuget.org `Microsoft.ML.OnnxRuntime.DirectML` 1.24.4 y `Microsoft.AI.DirectML` 1.15.4 | Huellas en `tools/zing/preparar.py` | ONNX Runtime, MIT. DirectML, licencia de Microsoft: no es libre; se puede redistribuir dentro de una aplicación para Windows o Xbox | Solo cabeceras y licencias; las bibliotecas no se versionan |
| `external/zing` | Pesos de AnimeSR v2 (`github.com/TencentARC/AnimeSR`) y RIFE 4.26 (`github.com/hzwer/Practical-RIFE`), convertidos a ONNX | SHA-256 en `sageclean.json` | Apache-2.0 y MIT, también los pesos | Dos ficheros |
| `external/charis-sil` | Charis SIL Regular, `software.sil.org/charis` | Versión 6.101, SHA-256 `346337374aa347d64ee015b26d441f1970d8631914e2f3941b00e1c4761e28c5` | SIL Open Font License 1.1, © 1997-2022 SIL International, nombres reservados «Charis» y «SIL» | Fuente sin modificar y `OFL.txt` |

IronGS incluye stb_image (MIT o dominio público), xxHash (BSD-2-Clause) y FSR1 (MIT).

Licencia del proyecto: Apache-2.0 (`LICENSE`, `NOTICE`). Auditoría: `reports/AUDITORIA_LICENCIAS_Y_PROCEDENCIA.md`.
`tools/kit/licencias/LLVM-LICENSE.txt` es el texto oficial de `llvmorg-23.1.4`, sin modificar.

## Excluido o podado

- **Nunca importado:** `docs/media` del runtime, dos vídeos de otro juego.
- **Podado, recuperable del historial:** bancos, ejemplos e informes de IronGS; anfitriones web y SDL2, lector de estados
  MGS y guiones de GT3, GT4 y MGS del runtime.
- `profiles/gt4` se conserva porque lo usan las pruebas heredadas de IronGS. DQ8 no lo carga.

## Cambios propios sobre lo importado

| Fichero | Cambio |
|---|---|
| `external/irongs/src/shaders/hw_pixel_uber.frag` y `CMakeLists.txt` | Cuarentena de la regla de coordenadas |
| `external/ps2rt/runtime/src/gs/gs.cpp` | El observador ve las lecturas LOCAL→HOST también cuando dibuja el rasterizador propio. Recibe una copia |
| `external/ps2rt/CMakeLists.txt` | Poda y rutas relativas al subproyecto |
| `external/ps2rt/runtime/src/kernel.cpp` | F1: llamadas instaladas por el juego |
| `external/ps2rt/runtime/include/ps2/state.hpp` | F2: el relleno de las estructuras se guarda a cero |
| `external/ps2rt/tests/gt3_state_test.cpp` | F2: versión de estado esperada, 11; la no admitida de ejemplo pasa a 12 |
| `external/ps2rt/runtime/src/system.cpp`, `iop/sio2.*`, `include/ps2/system.hpp` | F2: estado en memoria, punto seguro para una acción y lectura de la tarjeta montada |
| `external/ps2rt/runtime/src/gs/gs.cpp`, `iop/sif.cpp`, `iop/spu2.cpp` | F2: estado versión 11, con los cuatro datos que faltaban (`docs/ADVENTURE_SAVE.md`) |
| `external/ps2rt/runtime/src/host_path.hpp`, `disc.cpp`, `iop/sio2.cpp`, `system.cpp` | F3: las rutas son UTF-8 también en Windows |
| `external/ps2rt/runtime/include/ps2/{state,system}.hpp`, `src/system.cpp` | F3: secciones del estado con nombre; `Cpu::base`, auxiliar del traductor, se guarda a cero |
| `external/ps2rt/runtime/include/ps2/gs_observer.hpp`, `src/gs/gs.cpp` | F3: `skip_primitives()`, solo para el laboratorio |
| `tools/isa_gate.py` | F3: objetos en paralelo |
| `external/ps2rt/recomp/vurecomp.cpp` | OOMPH F3: segunda traducción, rápida, con los indicadores resueltos y dos versiones por programa. La primera sale igual, byte a byte |
| `external/irongs/src/pixel/hw_gs_exact.hpp`, `shaders/hw_exact.glsl` | F4: **propios, no son de IronGS.** Atributos enteros a x1 |
| `external/irongs/src/cpuref/*`, `writeback/hw_gs_writeback.*`, `shaders/hw_pixel_uber.frag`, `hw_vertex.vert` y su `CMakeLists.txt` | F4: la referencia y el shader usan esos planos; realimentación por primitiva; ventana de dibujo ampliada para que no se recorten triángulos |
| `external/irongs/src/core2/core2_renderer.*`, `core2_draw_rules.hpp`, `gs_device.hpp` | F4: destinos que comparten memoria, formatos de byte alto, destinos nuevos con su contenido real y bajadas en orden. Recorte de sprites sin filtro a más de x1 |
| `external/irongs/src/core2/core2_gpu*.cpp`, `core2_api_counts.hpp` (propio) | F4: planos enteros en las tres API y contador de llamadas |
| `external/irongs/src/frontend/*` | F4: no se captura a mitad de una subida; relleno de los registros a cero |
| `external/irongs/src/writeback/tests/hw_writeback_tests.cpp` | F4: cuatro expectativas que exigían el resultado inexacto anterior, con el motivo escrito en cada una |
| `external/irongs/src/hle/depth_hle.*` | OOMPH F3: **propio, no es de IronGS.** DepthHLE, `docs/DEPTHHLE.md` |
| `external/irongs/include/coregs/coregs.h`, `src/hw_gs_backend.cpp`, `src/writeback/hw_gs_writeback.*`, `src/core2/core2_renderer.*` | OOMPH F3: `save_registers()`, los registros del GS sin tocar la gráfica |
| `external/ps2rt/runtime/src/vu_micro.*`, `include/ps2/vu_ops.hpp`, `host/main.cpp` | F4: la función vacía que ocultaba el VU1 traducido pasa al anfitrión de ejemplo; recuento de programas |
| `external/ps2rt/runtime/include/ps2/{gs_observer,system}.hpp`, `src/gs/gs.cpp`, `src/system.cpp` | F4: el observador puede dar la memoria del GS y su estado |

| `external/ps2rt/runtime/src/iop/spu2.*`, `spu2_gauss.hpp` (propio) | F5: interpolación gaussiana de 4 puntos, envolventes y caída hasta el silencio según psx-spx; aviso de lo no emulado y de cortes de la música |
| `external/ps2rt/runtime/include/ps2/system.hpp`, `src/system.cpp`, `src/disc.cpp` | F5: estado versión 12 (tres muestras por voz), `audio_use()` y aviso de lecturas del disco |
| `external/ps2rt/tests/gt3_state_test.cpp` | F5: versión de estado esperada, 12; la no admitida de ejemplo pasa a 13 |
| `external/irongs/include/coregs/coregs.h`, `src/hw_gs_backend.cpp`, `src/writeback/hw_gs_writeback.*`, `src/core2/core2_renderer.*` | F5: `failure()`, para saber que la GPU ha fallado, e `inject_failure()`, para probarlo |
| `external/irongs/src/core2/core2_upload.cpp`, `core2_upload_fixture.cpp` | F6: subidas T8H, T4HL y T4HH por columnas SSE2; el resto de arquitecturas sigue píxel a píxel, con los mismos bytes |
| `external/irongs/src/core2/core2_renderer.cpp` | F6: leer solo el byte alto de un búfer de 24 bits no baja nada de la GPU; el vector de planos se reutiliza; censo de subidas y copias, solo diagnóstico |
| `external/irongs/src/writeback/hw_gs_writeback.cpp` | F6: a x1, la zona de textura leída se calcula con los píxeles de cada primitiva, sin el texel de margen |
| `external/irongs/src/pixel/hw_gs_exact.hpp` (propio) | F6: mismos planos, bit a bit, sin llamadas a la biblioteca de C |
| `external/irongs/src/core2/core2_gpu_dx12.cpp` | F6: los argumentos de cómputo repetidos no se vuelven a enlazar; un envío cada 160 lotes en GPU dedicadas (antes 64) |
| `external/irongs/src/core2/core2_gpu_queue.*` (propio), `core2_renderer.*`, `hw_gs_backend.cpp`, `writeback/hw_gs_writeback.*` | F6: las órdenes de la GPU se graban en su propio hilo, en las tres API; se vacía la cola antes de presentar |
| `external/irongs/src/core2/core2_gpu.cpp`, `core2_gpu_dx11.cpp`, `core2_draw_rules.hpp`, `cpuref/cpuref_draw.*` | F6: envío cada 160 lotes en GPU dedicadas también aquí; copia de vértices y esquinas sin llamadas |
| `external/irongs/src/core2/core2_renderer.cpp`, `core2_gpu.cpp`, `core2_gpu_dx12.cpp` | F6: los parches contiguos de una imagen se unen en uno; Vulkan y D3D12 envían también tras 512 órdenes sin dibujos |
| `external/irongs/src/core2/core2_draw_rules.hpp` | F6: los vértices se copian por bloques a la memoria de la GPU |
| `external/irongs/src/config/irongs_switches.def` | F6: `HIGH_COLUMNS`, `HIGH_READS`, `TIGHT_FOOTPRINT` y `GPU_THREAD`, para comparar con lo anterior |
| `external/irongs/src/core2/core2_gpu_queue.cpp` | F7: `Wake()` ya no borra `asleep_`; un aviso perdido podía dejar bloqueado el hilo de la GPU |
| `external/irongs/src/core2/core2_renderer.cpp`, `core2_renderer.hpp`, `src/config/irongs_switches.def` | F7.1: no se espera a la GPU para releer unos bloques que una subida posterior al último dibujo ha escrito enteros. `FRESH_READS=0` vuelve a lo anterior |
| `external/irongs/include/coregs/coregs.h`, `src/hw_gs_backend.cpp`, `src/core2/core2_renderer.cpp`, `src/writeback/hw_gs_writeback.cpp` y `.hpp` | F7.1: `commit_picture()` cierra una imagen sin que pase un campo, para componer varias dentro del mismo |
| `external/irongs/src/memory/hw_memory.cpp`, `hw_memory_tests.cpp` | F7.1: las copias dentro de la memoria del GS van por filas si origen y destino no comparten páginas; prueba nueva con 300 copias al azar |
| `external/ps2rt/runtime/src/iop/hw.cpp`, `hw.hpp`, `spu2.cpp` | F8: la dirección del DMA (`MADR`) avanza con cada bloque que toma la SPU2 por AutoDMA. Antes se quedaba en el comienzo y el juego reescribía sonido que aún no había sonado (R14) |
| `external/irongs/include/coregs/coregs.h`, `src/hw_gs_backend.cpp` | F8: `set_picture()` enseña una imagen dada en lugar de la del GS, sin tocar su estado, y la entrega sin copiarla otra vez; `ScanoutRequest::native` da la imagen al tamaño interno |
| `external/irongs/include/coregs/overlay.h`, `src/core2/core2_held_sprites.hpp`, `core2_overlay_picture.hpp` | F9: **propios, no son de IronGS.** Rectángulos que el anfitrión reconoce, apartados y dibujados a la resolución de salida |
| `external/irongs/include/coregs/coregs.h`, `src/hw_gs_backend.cpp`, `src/writeback/hw_gs_writeback.*`, `src/core2/core2_renderer.*` | F9: `set_sprite_overlay()` y su paso por el renderizador. Sin él, no se ejecuta nada nuevo |
| `external/irongs/src/core2/gs_device.hpp`, `core2_gpu*.cpp` y `.hpp`, `src/shaders/core2_present_scale.comp` | F9: `OverlaySprites()`, el paso que los pone sobre la imagen ya ampliada, en las tres API |
| `external/irongs/src/core2/core2_renderer.cpp`, `config/irongs_switches.def` | OOMPH F3: a escala, las copias 1:1 de 16 bits se leen sin filtrar (`BIT_COPY`) |
| `external/irongs/src/core2/core2_renderer.cpp`, `src/writeback/tests/hw_writeback_tests.cpp`, `tests/CMakeLists.txt` | OOMPH F4: a escala, los sprites vacíos no deciden por su lote y los de un texel por píxel sin filtro leen el texel del GS. Prueba `hw_core2_unit_sprites` |
| `external/irongs/src/core2/core2_state_list.hpp` (propio), `core2_variants.hpp`, `core2_gpu*.cpp` y `.hpp`, `gs_device.hpp`, `core2_renderer.*`, `writeback/hw_gs_writeback.*`, `hw_gs_backend.cpp`, `include/coregs/coregs.h`, y las pruebas | OOMPH F4: `ready_shaders()`, los sombreadores de una sesión antes de empezarla, y la lista de estados que sobrevive a un cambio de motor. Prueba `hw_core2_ready_shaders` |
| `external/irongs/src/core2/core2_gpu.cpp`, `core2_gpu_dx11.cpp`, `core2_gpu_dx12.cpp`, `config/irongs_switches.def` | OOMPH F3: un lote de líneas va en una sola orden, ordenado por la gráfica (`ORDERED_LINES`) |
| `external/irongs/src/shaders/core2_line_quad.hlsl` | OOMPH F3: grosor de la línea de D3D11 a escala (R28) |
| `external/irongs/src/writeback/tests/hw_writeback_tests.cpp`, `tests/CMakeLists.txt` | OOMPH F3: líneas mezcladas en las tres API |
| `external/irongs/src/core2/core2_dxil_pack.hpp` (nuevo), `core2_variants.hpp`, `core2_gpu_dx12.cpp/.hpp`, `config/irongs_switches.def`, y la prueba `hw_core2_dxil_pack` | OOMPH F4: sombreadores de D3D12 ya compilados con el producto (`COREGS_HW_DXIL_PACK`) |

La tabla gaussiana y las reglas de la envolvente salen de la documentación **psx-spx** (`psx-spx.consoledev.net/soundprocessingunitspu`), leída el
2026-12-26. Son datos del hardware de la SPU de PlayStation; no se ha mirado código de ningún emulador. Que la SPU2 las conserve es una hipótesis.

## Cuarentena de `cebcbeb`

`cebcbeb` cambió cómo se redondean las coordenadas UV fijas. `ALCHEMY_UV_CUARENTENA` elige la regla al compilar:

| Opción | Regla | SPIR-V del uber shader |
|---|---|---|
| `OFF`, por defecto | La anterior, `b7b0c5e` | Idéntico al de `b7b0c5e` |
| `ON` | La de `cebcbeb` | Idéntico al de `cebcbeb` |

La identidad se comprobó con una combinación de opciones del shader (interlock, Z temprana y fila de paleta).
**Decidido en F4: se queda en `OFF`.** A x1 el texel se calcula con enteros y ninguna de las dos reglas interviene, con cero diferencias. A más de x1 rige la anterior.

## Riesgo de licencia R3

El README del runtime dice que PCSX2 y Play! fueron referencia de comportamiento. No se conoce código GPL copiado, pero no hay
auditoría de similitud. No bloquea el trabajo local. **Bloquea publicar** hasta hacerla. El GS del runtime no se usa como fuente de AlchemyGS.
Los historiales contienen correos de autores: también se revisan antes de publicar.
