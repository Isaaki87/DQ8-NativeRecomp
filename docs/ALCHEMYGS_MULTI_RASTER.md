# AlchemyGS Multi-Raster: diseño preliminar

**Estado:** revisión 2, corregida tras la auditoría del 2026-12-26
(`reports/INFORME_AUDITORIA_MULTI_RASTER_CLAUDE1.md`). Pendiente de Claude 2. No hay código. Leyenda: **[E]** medido en los proyectos heredados · **[C]** conocimiento general de
las GPU, por confirmar con sondeo · **[H]** hipótesis · **[O]** objetivo.

## 1. Decisión propuesta

**Decisiones preliminares del propietario:** hardware como ruta principal; compute pura solo con necesidad demostrada; igualdad exacta de memoria GS
a x1 como objetivo; selección automática, nunca delegada al usuario; un único núcleo y semántica; escala interna máxima x2.

Un solo núcleo GS con **dos productores de fragmentos** (rasterizador hardware y compute), **una sola semántica de píxel** y una ruta
híbrida que elige entre ambos por tramo de dibujo.

- **Ruta principal:** hardware. Es la que se implementa primero, sobre la base de IronGS.
- **Ruta híbrida:** la segunda, y solo si las trazas de DQ8 muestran tramos en los que compute gana.
- **Ruta compute pura:** última. Entra únicamente si un dispositivo real la necesita.

Las tres quedan previstas en la interfaz desde el principio, pero cada una tiene que ganarse su implementación.

## 2. Por qué

El GS exige tres cosas incómodas en una GPU moderna: orden estricto entre primitivas que comparten píxel, mezcla con redondeo propio y
memoria que el juego relee con otro formato.

| Evidencia heredada | Lectura |
|---|---|
| TTNR (compute, todo por atómicos): 240–270 envíos por fotograma y cerca del 40 % del tiempo de GS en barreras, medido en una RTX 4080 S [E] | Compute puro sufre por sincronización. Que esto explique la lentitud en Maxwell es [H] |
| El mismo motor en D3D11: 2,2 veces más tiempo de GPU por barreras implícitas [E] | Compute puro es mala apuesta para D3D11 |
| IronGS: triángulos por compute exactos, cerrados por rendimiento y consumo [E] | Pierde contra hardware **con** acceso ordenado. **Sin** él, agrupado, ganó en tiempo (5,05 frente a unos 8,2 ms) en una RTX 4080 S |
| IronGS en RX 570, sin acceso ordenado: unas 2.100 barreras por VBlank y GPU 16,80 ms. Aparte, 12,54 ms de CPU esperando lecturas de la GPU [E] | Son **dos problemas distintos**. El segundo lo atacan los guardados diferidos de `cebcbeb` |
| IronGS en D3D11: separar en grupos sin píxeles compartidos conserva el orden sin vistas ordenadas [E] | Hay un camino exacto para GPU antiguas |

Conclusión: el objetivo es **tiempo de GPU y CPU (P50 y P99) y energía, con memoria exacta**. Reducir sincronizaciones es un medio. Se cuentan por
separado esperas de la CPU, barreras, pasadas rotas y envíos, y solo se ataca lo que las medidas señalen.

## 3. Arquitectura

```text
GIF / registros ─► Frontal ─► Tramos ─► Planificador ─► Ruta H ─┐
                     │        (IR)          │       └─► Ruta C ─┤─► Memoria GS ─► ZoomScaler ─► Presentación
                     └── CLUT, páginas ─────┘                   │   (propiedad por página)
                                    Referencia CPU ◄── SageTest ┘
```

1. **Frontal único.** Interpreta GIF y registros, y no conoce la ruta.
2. **Tramo (IR).** Primitivas en coordenadas GS de punto fijo, estado normalizado, páginas leídas y escritas, clase de mezcla, y si se
   solapa o lee su propio destino. Es inmutable: el mismo tramo puede enviarse a cualquier ruta o a la referencia.
3. **Semántica compartida.** Un único código fuente para cobertura, profundidad, textura, niebla, test alfa, DATE y mezcla, traducido a
   SPIR-V, DXIL y DXBC. **Ninguna ruta puede tener su propia versión de una regla.**
   El hardware decide la cobertura; los atributos deben calcularse con enteros, sin derivadas ni interpolador [O]. IronGS **no** lo hace hoy: sus
   resultados difieren de su referencia de CPU, de su compute y entre GPU distintas [E].
4. **Memoria GS** con propietario por página (CPU o GPU) y transiciones contadas. H y C comparten la misma imagen: cambiar de ruta no copia.
5. **Planificador.** Agrupa tramos independientes y decide la ruta.
6. **Backends** Vulkan, D3D12 y D3D11. Solo exponen recursos, envíos y sincronización.

### Clases de tramo

| Clase | Condición | Ruta H | Ruta C |
|---|---|---|---|
| **A** directa | Sin mezcla, o mezcla que el hardware reproduce exactamente | Mezcla fija; sumas y restas con el producto truncado en el shader; Z16/Z24 en D32F [O] | Innecesaria |
| **B** programable sin solape | Mezcla especial, sin píxeles compartidos | Lectura y escritura en el shader | Posible |
| **C** programable con solape | Hay que respetar el orden | Acceso ordenado si existe; si no, grupos sin solape | **Candidata principal** |
| **D** realimentación | Lee lo que acaba de dibujar | Copia o cambio de formato | Candidata |

La profundidad de 32 bits del GS y la mezcla truncada no equivalen a las del hardware en general. Cada caso de clase A debe demostrarse
contra la referencia; ante la duda, el tramo es B o C.

## 4. Dispositivos previstos

Todo es [C] salvo lo indicado. **Ningún modelo se asigna a una ruta por su nombre:** se sondean capacidades y se mide.

| Familia | Límite relevante | Ruta inicial esperada |
|---|---|---|
| NVIDIA Kepler | Nivel 11_0: el backend D3D12 de IronGS no le sirve; sin acceso ordenado | H, preferencia D3D11 |
| AMD GCN y Polaris | Sin vistas ordenadas; compute razonable | H con grupos; **híbrida** como candidata |
| AMD RDNA (ROG Ally X) | Acceso ordenado en Vulkan en la Ally X [E]; en RX 6600 el controlador falla al compilarlo [E] | H; híbrida si baja el consumo |
| Intel | Varía mucho entre generaciones; memoria compartida | H |
| Móviles por teselas | Romper el pase es caro; a veces falta mezcla de doble fuente [E, informe de Tekken 4 Android] | H con pocas pasadas y texturas por la caché. Leer el destino en la tesela, solo como variante opcional |
| NVIDIA modernas | Sin límite conocido | H |

Mínimo propuesto: D3D11 nivel 11_0 o Vulkan 1.1 con extensiones sondeadas. IronGS pide hoy Vulkan 1.2, `dualSrcBlend` y
`fragmentStoresAndAtomics` [E]; un parche heredado ya funcionó con Vulkan 1.1 en una Adreno 619 [E]. Solo es «soportado» lo probado en
hardware real; el resto es «previsto».

## 5. Selección automática

1. **Sondeo:** qué rutas y API son posibles.
2. **Exclusión:** controladores con fallos conocidos, por versión y con caducidad.
3. **Regla fija por capacidades.** Una medida corta con tramos sintéticos solo desempata, y con margen amplio: el ruido heredado es de ±1 ms.
4. **Caché** por GPU, controlador y versión del motor; se repite si algo cambia.
5. **Vigilancia:** la ruta se elige **solo al arrancar**. Si falla, se marca y se cambia en el siguiente arranque. La lentitud nunca la cambia en
   plena partida. Tras perder el dispositivo, la memoria que solo estaba en la GPU no se puede recuperar.
6. **Solo son automáticas las rutas certificadas como idénticas.**

No habrá opción de rasterizador en la interfaz. Una variable de laboratorio permitirá forzarla solo para SageTest, y el registro dirá siempre
qué ruta se eligió y por qué.

**Contrato:** a x1 las rutas dan la misma memoria GS. Si una diferencia resulta inevitable se documenta, se acota y se aprueba. Sin ese
contrato, la selección automática haría que dos usuarios vieran juegos distintos.

## 6. Progresivo, 60 Hz y escalado

Requisito del propietario (2026-12-26): **imagen progresiva y salida a 60 Hz desde el principio.**

- **Progresivo.** El juego arranca en PAL entrelazado de 512×448. Hay dos vías: componer en progresivo las líneas completas que el juego ya
  dibuja, o activar sus modos 480p. **Se propone la primera**, porque no cambia el juego. Falta confirmar con una traza que las 448
  líneas se dibujan completas [H].
- **Salida a 60 Hz.** La presentación tendrá su propio reloj. Hasta certificar el audio, la simulación sigue a 50 campos y 25/50 FPS.
  Mostrar 50 imágenes en 60 refrescos repite 10 por segundo y se nota; con VRR, como en la ROG Ally X, la pantalla puede seguir a 50 Hz.
- **60 FPS reales** es otra fase y afecta a la simulación, no al GS (ver `RECONOCIMIENTO_PAL.md`, sección 4).

**Escala interna:** x1 a **x2 como máximo**, limitada en el núcleo. ZoomScaler cubre el resto hasta la pantalla con factor fraccionario. Empieza
con bilineal y Lanczos, uno de ellos por defecto; FSR 1 como opción. IronScaler no se hereda: S1 y S2 fueron NO-GO.

## 7. Viabilidad: qué debe demostrarse y en qué orden

| Puerta | Prueba | Sigue si | Se detiene si |
|---|---|---|---|
| **M0** Censo PAL | Clases A–D; opacos, sumas y restas; Z16/24/32; realimentaciones; lecturas; pasadas; páginas. Campo, ciudad, combate, menú y vídeo | Recuento repetible en dos pasadas | El censo no es repetible |
| **M1a** Importación | IronGS sin cambios de comportamiento | Igual que IronGS sin modificar en las mismas trazas de DQ8 | Diferencia sin explicar |
| **M1b** Exactitud | Atributos enteros, H contra CPU y entre API, en la RTX, la Ally X y WARP | **0 palabras GS distintas** a x1 y coste aceptado por el propietario | Coste inasumible: el propietario decide el contrato |
| **M2** Sin acceso ordenado | Vías 1–4, con el acceso ordenado apagado | Exacta y dentro del presupuesto | Fuera de presupuesto: abre M3 |
| **M2-F** Certificación física | M2 en GCN/Polaris real | Pasa | Sin tarjeta: «previsto, no soportado»; **no bloquea la Ally X** |
| **M3** Híbrida | Prototipo con las clases que M2 no resuelva | Exacta, ≥ 15 % del fotograma en P50 y P99, reloj fijo, 5 rondas alternadas, sin más consumo | No llega |
| **M4** Compute | Dispositivo concreto, presente y probado con H e híbrida | Aprobación del propietario | No existe |

Las vías 1–4 de M2 están en la sección 11 de la auditoría. Presupuesto propuesto [O]: P99 de GPU ≤ 10 ms a x1 en la tarjeta objetivo.
El 15 % es una propuesta: menos no compensa mantener otra ruta.

**Riesgos:** las transiciones entre rutas pueden comerse la ganancia; tres rutas por tres API multiplican las pruebas; no hay constancia de
acceso a una Kepler, GCN o Polaris física. Sin ese hardware, M2 solo puede simularse y no certificarse.

**Estado en F4:** M0 y M1a, superadas. M1b, a cero en la RTX y WARP; pendiente en la Ally X. M2, medida y **no superada**: `reports/AUDITORIA_RASTER_F4.md`.

## 8. Preguntas para la auditoría

1. ¿Se aprueban estas puertas y la elección de ruta solo al arrancar?
2. ¿Es M1b la primera prueba técnica después del censo?
3. Base recomendada: `cebcbeb`, con su regla de coordenadas de textura en commit propio y en cuarentena. Se decide con trazas de DQ8.
