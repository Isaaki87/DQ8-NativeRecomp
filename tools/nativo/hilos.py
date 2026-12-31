#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""CPU de cada hilo, memoria y vatios del juego en tiempo real, medidos desde fuera: el motor no se toca. Solo Windows.

    python tools/nativo/hilos.py SALIDA.jsonl escena:modo ...     modo: original, hoy (Modo mejorado) o hle (con DepthHLE)

Cada hilo se reconoce por la funcion con la que empezo, segun el mapa del ejecutable. Usa copias de las partidas del banco de pruebas."""
import atexit,bisect,ctypes as C,ctypes.wintypes as W,csv,json,os,re,shutil,subprocess,sys,tempfile,time
sys.stdout.reconfigure(encoding='utf-8')
SP=tempfile.mkdtemp(prefix='alchemy_hilos_'); atexit.register(shutil.rmtree,SP,True); EXE=os.path.abspath('build/bin/DQ8 Native Recomp.exe')
k=C.WinDLL('kernel32',use_last_error=True); nt=C.WinDLL('ntdll')
k.OpenThread.restype=k.OpenProcess.restype=k.CreateToolhelp32Snapshot.restype=W.HANDLE
for f in (k.CloseHandle,k.QueryThreadCycleTime,k.GetThreadTimes,k.ReadProcessMemory,k.Thread32First,k.Thread32Next): f.argtypes=None
class TE(C.Structure): _fields_=[('s',W.DWORD),('u',W.DWORD),('tid',W.DWORD),('pid',W.DWORD),('b',W.LONG),('d',W.LONG),('f',W.DWORD)]
class PM(C.Structure): _fields_=[('cb',W.DWORD),('pf',W.DWORD)]+[(n,C.c_size_t) for n in('peakws','ws','a','b','c','d','pagefile','peakpagefile','priv')]
sim=[]
for l in open('build/bin/DQ8 Native Recomp.map',encoding='utf-8',errors='replace'):
    m=re.match(r'\s*0001:[0-9a-f]+\s+(\S+)\s+([0-9a-f]{16})',l)
    if m: sim.append((int(m[2],16)-0x140000000,m[1]))
sim.sort(); dirs=[a for a,_ in sim]
PAPEL=[('QueuedDevice','cola de la grafica'),('present_paced','presentacion'),('??play@','juego (EE)'),('take_loop','cola del juego + VU1 auxiliar'),('read_loop@DepthLane','lector de DepthHLE'),('handed_loop','VU1 y Cadence'),('vu_loop@Cadence','VU1 y Cadence'),('run_vu_thread','VU1'),('render_loop','render'),('spec_worker','sombreadores'),('Run@GpuQueue','cola de la grafica'),('GpuQueue','cola de la grafica'),('device','sonido')]
def nombre(h,ph,base):
    pbi=(C.c_uint64*6)(); 
    if nt.NtQueryInformationThread(W.HANDLE(h),0,pbi,48,None): return None
    teb=pbi[1]; b=(C.c_uint64*2)(); n=C.c_size_t()
    if not k.ReadProcessMemory(W.HANDLE(ph),C.c_void_p(teb+8),b,16,C.byref(n)): return None
    top=b[0]; q=(C.c_uint64*1024)()
    if not k.ReadProcessMemory(W.HANDLE(ph),C.c_void_p(top-8192),q,8192,C.byref(n)): return None
    v=[]
    for x in reversed(q):
        r=x-base
        if 0x1000<=r<=0x5c7a000:
            v.append(sim[bisect.bisect_right(dirs,r)-1][1])
    t=' '.join(v)
    for a,p in PAPEL:
        if a in t: return p
    if 'main' in t: return 'juego (EE) y ventana'
    return 'otro: '+t[:90] if v else 'sistema/controlador'
b=json.load(open('tools/sagetest/banco/banco.json',encoding='utf-8')); b=b.get('escenas',b)
for i,caso in enumerate(sys.argv[2:]):
    es,modo=caso.split(':'); e=b[es]; g=f'{SP}/run/hilos'; shutil.rmtree(g,ignore_errors=True); os.makedirs(g+'/a/estados')
    shutil.copy('partidas/pruebas/'+e['tarjeta'],g+'/a/tarjeta.ps2'); shutil.copy('partidas/pruebas/'+e['estado'],g+'/a/estados/1.alcsave')
    c=[EXE,'jugar','--elf','generated/SLES_539.74.elf','--iso','ISO/DQVIII.iso','--perfiles',g,'--perfil','a','--reanudar','1','--repetir-mando','tools/sagetest/banco/'+e['mando'],'--ventana','--volumen','0','--api','vulkan','--escala','2','--parar',str(e['hasta']+1)]+{'original':[],'hoy':['--modo','pc','--fps','60'],'hle':['--modo','pc','--fps','60','--depthhle','si']}[modo]
    so=subprocess.Popen([os.path.abspath('build/bin/alchemy_sonda.exe'),'--salida',g+'/w.csv','--cada','500'],stdin=subprocess.PIPE,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
    out=open(g+'/s.log','wb'); t0=time.time(); p=subprocess.Popen(c,stdout=out,stderr=subprocess.STDOUT); ph=int(p._handle)
    pbi=(C.c_uint64*6)(); nt.NtQueryInformationProcess(W.HANDLE(ph),0,pbi,48,None); ba=C.c_uint64(); k.ReadProcessMemory(W.HANDLE(ph),C.c_void_p(pbi[1]+0x10),C.byref(ba),8,None)
    H={}; N={}; S=[]; pico=0
    while p.poll() is None and time.time()-t0<240:
        sn=k.CreateToolhelp32Snapshot(4,0); te=TE(); te.s=C.sizeof(te); ok=k.Thread32First(W.HANDLE(sn),C.byref(te))
        while ok:
            if te.pid==p.pid and te.tid not in H:
                h=k.OpenThread(0x0040|0x0800|0x0008,False,te.tid)
                if h: H[te.tid]=h
            ok=k.Thread32Next(W.HANDLE(sn),C.byref(te))
        k.CloseHandle(W.HANDLE(sn)); f={}
        for t,h in H.items():
            if (N.get(t) or 'otro').startswith(('otro','sistema')): N[t]=nombre(h,ph,ba.value) or N.get(t)
            a=[C.c_uint64() for _ in range(4)]; k.GetThreadTimes(W.HANDLE(h),*[C.byref(x) for x in a]); f[t]=(a[2].value+a[3].value)/1e7
        m=PM(); m.cb=C.sizeof(m); k.K32GetProcessMemoryInfo(W.HANDLE(ph),C.byref(m),m.cb); S.append((time.time()-t0,f,m.ws/2**20,m.priv/2**20)); pico=max(pico,m.peakws/2**20); time.sleep(.5)
    if p.poll() is None: p.kill(); print(caso,'TOPE')
    so.stdin.close()
    try: so.wait(3)
    except subprocess.TimeoutExpired: so.kill()
    out.close(); tx=open(g+'/s.log',encoding='utf-8',errors='replace').read()
    memoria=[(round(x[0]),round(x[3])) for x in S[::10]]
    fin=len(S)-3; ini=fin//3; dt=S[fin][0]-S[ini][0]; d={}
    for t in S[fin][1]:
        n=N.get(t) or '?'; d[n]=d.get(n,0)+100*(S[fin][1][t]-S[ini][1].get(t,0))/dt
    gg=lambda r:(re.findall(r,tx) or ['-'])[-1]; w=[x for x in csv.DictReader(open(g+'/w.csv'))]; w=w[len(w)//3:-3]
    med=lambda n:round(sum(float(x[n]) for x in w if x.get(n))/max(1,sum(1 for x in w if x.get(n))),1)
    l=dict(caso=caso,memoria_mb=memoria,seg=round(time.time()-t0,1),rc=p.returncode,imagenes=gg(r' imagenes=(\d+)'),renunciadas=gg(r'renunciadas=(\d+)'),tarde=gg(r'tarde=(\d+)'),silencio=gg(r'silencio_ms=([\d.]+)'),perdidos=gg(r' perdidos=(\d+)'),contestar=gg(r'contestar_ms=(\S+)'),hle=gg(r'depthhle (lecturas.*?) contestar'),segundos=gg(r' segundos=([\d.]+)'),
      cpu_w=med('cpu_w'),gpu_w=med('gpu_w'),placa_w=med('placa_w'),gpu_mhz=med('gpu_mhz'),gpu_pct=med('gpu_pct'),ws=round(max(x[2] for x in S)),priv=round(max(x[3] for x in S)),priv_med=round(sorted(x[3] for x in S[ini:fin])[(fin-ini)//2]),pico=round(pico),total=round(sum(d.values())),hilos={a:round(v,1) for a,v in sorted(d.items(),key=lambda x:-x[1]) if v>=.5})
    print(json.dumps(l,ensure_ascii=False),flush=True); open(sys.argv[1],'a',encoding='utf-8').write(json.dumps(l,ensure_ascii=False)+'\n')
