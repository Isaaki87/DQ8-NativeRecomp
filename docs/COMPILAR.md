# Compilar DQ8 Native Recomp

Esto es solo para quien desarrolla. El jugador no compila nada a mano: descarga el programa, pone su disco PAL y pulsa «Recompilar juego».

## Copia de desarrollo

Hace falta LLVM (`C:\Program Files\LLVM\bin` en el PATH), CMake, Ninja, Python 3, el SDK de Windows, el de Vulkan y las bibliotecas de Visual Studio.

```powershell
cmake --build build -j 12
```

```powershell
ctest --test-dir build -j 6
```

Si existe `generated/`, el código de la aventura va dentro del ejecutable. Es lo que usan las pruebas.

## El producto

```powershell
cmake --preset producto
```

```powershell
cmake --build --preset producto
```

Deja en `build/producto/Dragon Quest VIII Native Recomp/` una carpeta que funciona sola, de 244 MB:

| Contenido | Qué es |
|---|---|
| `DQ8 Native Recomp.exe` | El programa. No contiene código del juego. Solo depende de bibliotecas de Windows |
| `kit/` | Traductores EE y VU1, Clang y `lld-link` (LLVM), cabeceras propias y `kit.txt`, con la huella SHA-256 de cada fichero. Lo monta `tools/kit/montar.py` |
| `dxcompiler.dll`, `dxil.pack` | Compilador de Direct3D 12, de Microsoft, y sombreadores ya compilados |
| `alchemy_zing.exe`, `zing/` | Restauración de cinemáticas |
| `temas/`, `external/`, `licencias/`, `ISO/` | Aspecto, fuente Charis SIL, licencias y la carpeta donde poner el disco |

`-DALCHEMY_RECURSOS_LOCALES=ON` copia también `recursos/` (logotipo, mapa e icono) y pone el icono oficial en el ejecutable. Es solo para uso propio: **no se distribuye**. Por defecto
van el icono, el mapa y el rótulo propios de `temas/pergamino`.

`dxcompiler.dll` es el compilador que Direct3D 12 usa mientras se juega, con sus condiciones en `licencias/DXC.txt`. Se toma del SDK de Windows 10.0.26100, `Redist/D3D/x64`, y solo se acepta la versión revisada; `-DALCHEMY_DXC=CARPETA` indica otro sitio y, vacío, lo deja fuera. `dxil.pack` son los sombreadores conocidos ya compilados: la primera vez se tarda unos 20 minutos en hacerlo, y después solo lo que cambie. Lo intermedio queda en `build/dxil/`.

Los estados de dibujo conocidos, `src/gfx/estados_graficos.inc`, se amplían con `python tools/nativo/estados.py cache/shaders`. Para recogerlos hay que recorrer también x1.25, x1.75 y x3.

En el mismo disco, los ficheros grandes se montan con enlaces duros: no ocupan dos veces. Al copiar la carpeta a otro sitio salen completos.

## Qué hace Alchemy Builder

1. Comprueba el kit con sus huellas y el disco, por su huella completa.
2. Saca del disco el programa del juego. La ISO se lee donde está: no se copia ni se modifica.
3. Traduce el procesador principal y los 119 programas de VU1.
4. Compila los dos procesadores solo en la variante que mejor va en ese equipo: AVX2, SSE4.1 o SSE2. Las tres dan el mismo estado.
5. Enlaza `aventura/aventura.dll`, la carga en un proceso aparte, juega un tramo y, si termina bien, sustituye a la anterior.
6. Borra los temporales.

No usa el PATH, ni el registro, ni cabeceras o bibliotecas de Windows o de Visual Studio: el código traducido solo necesita 47 símbolos del programa y una biblioteca estándar mínima propia (`src/ee/kit/estandar`).
No descarga nada. La biblioteca lleva la huella del runtime y de los traductores: si cambian, el programa pide recompilar; si no, sigue valiendo tras actualizar.

## El paquete para publicar

```powershell
cmake --preset producto -DALCHEMY_RECURSOS_LOCALES=OFF -DALCHEMY_SALIDA="$PWD/build/candidato"
```

```powershell
cmake --build build/producto --target alchemy alchemy_zing eerecomp vurecomp
```

Después, `tools/kit/montar.py` con `--zip build/paquete/DQ8-NativeRecomp-v0.0.1-Windows-x64.zip` y los mismos argumentos que usa CMake. Deja el ZIP y su SHA-256. Se niega si la carpeta
tiene algo que no se publica: partidas, ajustes, código de la aventura, recursos oficiales, el icono oficial dentro del ejecutable o rutas de este equipo. Los ficheros van en la raíz del ZIP: así los busca el actualizador.

## Pendiente

- **Windows limpio y Windows N:** sin probar. Procedimiento, en `docs/WINDOWS_LIMPIO.md`.
- **Media Foundation:** se carga solo al restaurar cinemáticas, así que el juego debería arrancar en Windows N. Sin probar allí.
