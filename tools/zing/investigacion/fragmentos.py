# SPDX-License-Identifier: Apache-2.0
# Copyright (c) 2026 DQ8 Native Recomp contributors
# Comparacion de modelos de F8, tal como se uso. Espera pesos, fragmentos y codigo de terceros en cache/zing, que ya no esta: reports/INFORME_OPERACION_ALCHEMY_F8.md
# Extrae fragmentos cortos (no se versionan). nombre: video, primera imagen
import sys,subprocess; from pathlib import Path
B=Path(__file__).resolve().parent.parent; sys.path[:0]=[str(B.parent.parent/'tools/audio'),sys.argv[1]]
import inv
N=48; F={'pueblo':('P01_W.MVI',1700),'cara':('P01_W.MVI',2320),'castillo':('TOPO_W.MVI',620),'arpa':('605_W.MVI',2980),'altar':('1905_W.MVI',480),'creditos':('STAFF_W.MVI',5180),'aguila':('TAKA_W.MVI',180),'pluma':('END_W.MVI',150),'tigre':('E904/904_A1_W.MVI',88)}
for k,(n,a) in F.items():
    m=B/'frag'/(n.replace('/','_')+'.m2v')
    if not m.exists(): m.write_bytes(inv.es('/MOVIE/'+n)[0])
    d=B/'frag'/k; d.mkdir(exist_ok=True)
    subprocess.run([str(B/'ffmpeg/ffmpeg.exe'),'-v','error','-y','-i',str(m),'-vf',f'select=between(n\\,{a}\\,{a+N-1}),scale=in_color_matrix=bt601:in_range=tv:out_range=pc:flags=bicubic+accurate_rnd+full_chroma_int,format=rgb24','-fps_mode','passthrough','-start_number','0',str(d/'%03d.png')],check=True)
    print(k,len(list(d.glob('*.png'))))
