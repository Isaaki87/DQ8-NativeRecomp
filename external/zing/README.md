# Modelos de ZING

| Fichero | Modelo | Origen | Licencia del código y de los pesos |
|---|---|---|---|
| `restaurar.onnx` | AnimeSR v2, ×4 | https://github.com/TencentARC/AnimeSR | Apache-2.0, `LICENSE.AnimeSR.txt` |
| `intermedia.onnx` | RIFE 4.26 (`RIFEv4.26_0921`) | https://github.com/hzwer/Practical-RIFE | MIT, `LICENSE.RIFE.txt`. El README del proyecto lo dice expresamente de los modelos |

Son los pesos publicados, sin reentrenar, convertidos a ONNX de media precisión con `tools/zing/exportar.py`. No contienen datos del juego.
El acuerdo aparte que cita AnimeSR rige su conjunto de datos de entrenamiento, que aquí no se usa.
