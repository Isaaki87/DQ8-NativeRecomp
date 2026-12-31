# Cadence: Modo original y Modo PC

| | Modo original | Modo PC (experimental) |
|---|---|---|
| Se pide con | nada: es el de por defecto | `--modo pc --fps 30\|40\|50\|60` |
| Imágenes | las que hace el juego: 25 por segundo en 3D, 50 en el menú principal | las del límite, como mucho |
| Ritmo de la aventura, sonido, vídeos | el de la consola PAL | el mismo |
| Necesita | lo de siempre | GPU y dos hilos de proceso como mínimo; recomendado, cuatro núcleos |

Código: `src/cadence/`. En F7 era una herramienta de laboratorio; desde F7.1 es parte del producto, apagada mientras no se pida.

## 1. Cuatro relojes separados

| Reloj | Ritmo | Quién lo lleva | Depende de |
|---|---|---|---|
| Simulación | 50 campos por segundo; el juego avanza cada 2 (25) o cada 1 (50) | El hilo que emula | Nadie |
| Audio | 48 000 muestras por segundo | EchoAudio | La simulación; nunca de la imagen |
| Imagen | la número `n`, en el segundo `n/fps` de la simulación | `Cadence`, en el hilo del VU1 | Las listas de dibujo que ya ha enviado el juego |
| Presentación | ese mismo instante más un margen | El hilo de render | El reloj de la simulación |

La información va en un solo sentido, de la simulación a la imagen. Las imágenes intermedias no pueden cambiar la partida.

## 2. De dónde salen las imágenes

El juego entrega la lista de dibujo de la imagen N entera, dentro de un campo, y la enseña 40 ms después: hasta entonces se ve la N‑1. Ese hueco es el que se llena.

1. Se guarda el envío al VIF1 de N hasta que está completo.
2. Se empareja con el de N‑1. Cada matriz se reconoce por la geometría que la usa.
3. Para cada instante `t` se toma la lista de N‑1 con sus matrices (cámara, objetos y huesos) en la posición de `t`, y **se dibuja entera** en el VU1 y la GPU.
4. Se repiten los paquetes con los que el juego copia su búfer de trabajo a la pantalla.
5. La imagen del juego no se dibuja aparte si ningún instante cae justo en ella: la primera intermedia sube sus texturas y hace sus veces. Si alguien necesita
   la memoria gráfica exacta (una lectura, un estado guardado), antes se dibuja tal como la mandó el juego.

**Cuando el juego lee de la gráfica** (campo, magia, sol o luna en pantalla) el orden es otro: la escena se envía según llega, se dibuja tal como la mandó el
juego y se pide la lectura. Las intermedias se encargan justo detrás de esa petición, sin esperar a que el juego la reciba: la gráfica atiende en orden y el valor
sigue siendo el exacto. Salen hacia atrás desde la imagen nueva y todas son prescindibles. Analizar la escena también va detrás de la petición.

Tienen un presupuesto de tiempo, en el VU1 y en la gráfica (con sus marcas de tiempo), y un **margen que se aprende**: empieza en 6 ms, sube 1 si el juego va tarde y
6 si pierde un campo por ellas, hasta 12, y baja 1 cada 50 escenas a tiempo, o cada 1500 si ya se perdió alguno. Ese margen es de la gráfica: al VU1 se le piden 4 ms como mucho. Tras una pérdida se descansa 50 escenas, y
el doble cada vez, hasta 1600. Si la escena siguiente ya ha llegado, no se dibuja ninguna más de la anterior. Mientras se descansa la escena no se guarda ni se analiza y la última imagen se repite a 60 Hz sin bloquear el
render. Con intermedias, la imagen exacta no se enseña; por eso, si el render rechaza todas las de una escena, avisa al VU1 y se descansa de 3 a 50 escenas;
si sigue rechazándolas, el margen baja 1 ms por descanso, hasta los 6 iniciales.

**Qué es y qué no es.** Cada imagen es un dibujo completo de la geometría original. No se mezclan píxeles, no hay vectores de movimiento ni red neuronal.
Tampoco hay 60 pasos de simulación: el juego sigue decidiendo 25 o 50 veces por segundo, y entre dos decisiones las posturas se interpolan.
El mando se lee igual que en el original.

## 3. La aventura va primero

- **Margen.** Cada imagen sale en su instante más el mínimo con el que las últimas 32 llegaron a tiempo, 20 ms como mucho, o 36 si el juego lee de la gráfica. Se ajusta solo.
- **Renuncia.** Si una imagen no va a llegar, no se dibuja. Se decide dos veces: al encargarla y, con lo que ya se sabe del retraso, justo antes de dibujarla.
- **Prioridad.** El hilo que emula tiene un punto más de prioridad que los demás. Con pocos núcleos falta fluidez, no juego.
- **Guardar.** Capturar la máquina obliga al juego a esperar al render. Mientras dura, se renuncia a las imágenes de más y ninguna espera a su instante.
- **Cargar un estado** en marcha reinicia la cadencia: no se mezclan escenas de dos momentos.

## 4. Reglas que evitan errores de imagen

- **Solo se mezclan matrices completas:** tres ejes y una posición, o los tres ejes de las luces. En las mismas direcciones viajan parámetros de textura que, fila a
  fila, parecen ejes. Hasta F7.1 se miraba fila a fila, y al mezclar los de dos objetos distintos aparecía una tabla de madera que ninguna imagen del juego tenía.
- **La cámara se mezcla sin corregir la longitud de sus ejes.** Su posición ya lleva el giro dentro: así cada punto va en línea recta.
- **Un objeto va entero.** Si su matriz espera, sus luces y parámetros también.
- **Nada se inserta.** Lo que entra en cuadro aparece cuando lo enseña el juego. Insertarlo antes dibujaba con texturas que no estaban en memoria.
- **Un salto no es un movimiento.** Más de 60 unidades por imagen, u 8 si la identidad se deduce solo por el lugar en la lista, y el objeto espera a la imagen del juego.
- **Un cambio de plano no se interpola.** Se reconoce por la posición real del ojo, no por la traslación de la matriz: lejos del origen, girar la cambia mucho.
- **Las órdenes con interrupción se envían sin ella:** el juego no debe enterarse.
- **Si nada se ha movido, no se dibuja.**

## 5. Límites conocidos

- **Menús, vídeos y cargas** muestran sus propias imágenes: 50, 25 o las que tengan.
- El texto, los números y los efectos nuevos cambian a 25. Los que persisten se mueven al ritmo del límite.
- Los objetos muy rápidos se mueven en línea recta entre dos imágenes del juego: un arco de golpe se ve como un segmento.
- Dos objetos con la misma geometría se distinguen por su lugar en la lista. Si se cruzan a menos de 8 unidades, pueden intercambiarse durante una imagen.
- **Restos en el VU1.** Al acabar, su búfer de salida puede conservar vértices de una intermedia (106 bytes en la prueba), y un estado guardado en Modo PC los lleva.
  El juego no los lee: la RAM, el sonido, el disco y las imágenes siguientes salen idénticos. Quitarlos costaría una pasada más del VU1 por escena.
- El runtime no se toca: cambiarlo invalidaría los guardados rápidos. Por eso el modo sustituye desde fuera el bucle del hilo del VU1.

- **La primera lectura del sol se prevé** (`Options::expects_read`, `SkyRead`): sin eso encontraba dos escenas sin dibujar y paraba el juego 45-78 ms en la ROG Ally X. En el laboratorio, `--aviso-lectura 1`. Informe de F3, sección 14.

## 6. Laboratorio

```
alchemy_lab ... --gs d3d12 --cadencia 60 --ventana 1 --volumen 60
```

| `--cadencia` | Hace |
|---|---|
| `30`, `40`, `50`, `60` | Ese límite |
| `repetir` | Los mismos instantes con las imágenes del juego: sirve de control |
| `verificar` | Reconstruye N‑1 a partir de N‑2 y N, y guarda las dos para compararlas |
| `redibujar` | Vuelve a dibujar N‑1 en su propio instante: comprueba que el dibujo repetido es igual |

Con `--mando F` repite una grabación; sin ella, responden el teclado y el mando. **El laboratorio no escribe la tarjeta de memoria.**

| Herramienta | Comprueba |
|---|---|
| `tests/integracion_modos.py` | El producto: misma partida, sonido y estados en los dos modos |
| `tools/lab60/comparar.py` | Todo el estado de la consola, el sonido y el disco, con cada límite |
| `tools/lab60/imagenes.py` | Calidad de las intermedias; falla si pasa de sus límites |
| `tools/lab60/ventana.py` | Tiempo real en ventana: imágenes, renuncias, campos tarde y cortes |
| `tools/lab60/respuesta.py` | Del mando a la imagen, en los dos modos |
| `tools/nativo/rendimiento.py --cadencia pal,60` | Coste |
