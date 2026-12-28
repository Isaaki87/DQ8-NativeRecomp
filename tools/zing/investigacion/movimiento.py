# SPDX-License-Identifier: Apache-2.0
# Copyright (c) 2026 DQ8 Native Recomp contributors
# Comparacion de modelos de F8, tal como se uso. Espera pesos, fragmentos y codigo de terceros en cache/zing, que ya no esta: reports/INFORME_OPERACION_ALCHEMY_F8.md
# python py/movimiento.py modelo...: quita imagenes reales, las pide y las compara
import sys,time,json,importlib.util; from pathlib import Path
B=Path(__file__).resolve().parent.parent; G=next((B/'motion/gmfss').glob('GMFSS*')); sys.path[:0]=[str(G),str(B/'py')]
import torch,torch.nn.functional as F,numpy as np,cv2
from probar import lee,luma,psnr,ssim,FR
torch.set_grad_enabled(False); dev='cuda'
def carga(m,f,p=''): 
    d=torch.load(f,map_location='cpu',weights_only=True); d={k.replace('module.',''):v for k,v in d.items()}; r=m.load_state_dict(d,strict=False); assert not r.missing_keys,r.missing_keys[:4]; return m.eval().to(dev)
def modulo(n,f): s=importlib.util.spec_from_file_location(n,f); m=importlib.util.module_from_spec(s); s.loader.exec_module(m); return m
def rife(d):
    f=next((B/'motion'/d).rglob('IFNet_HDv3.py')); net=carga(modulo(d,f).IFNet(),f.parent/'flownet.pkl')
    def go(a,b,ts):
        with torch.autocast('cuda',torch.float16): return [net(torch.cat((a,b),1),t,[16,8,4,2,1])[2][-1].float() for t in ts]
    return go
def film():
    net=torch.jit.load(str(B/'motion/film_fp16.pt'),map_location='cpu').eval().half().to(dev)
    return lambda a,b,ts:[net(a.half(),b.half(),torch.full((1,1),t,device=dev).half()).float() for t in ts]
def gmfss():
    import model.softsplat_torch as st; sys.modules['model.softsplat']=st
    import model.GMFSS_infer_u as g; p=B/'motion/gmfss_union/train_log'; m=g.Model()
    for a,n in (('flownet','flownet'),('ifnet','rife'),('metricnet','metric'),('feat_ext','feat'),('fusionnet','fusionnet')): carga(getattr(m,a),p/(n+'.pkl'))
    def go(a,b,ts):
        with torch.autocast('cuda',torch.float16,enabled=False): r=m.reuse(a,b,1.0); return [m.inference(a,b,r,t).float() for t in ts]
    return go
MOD={'rife425':lambda:rife('rife425'),'rife426':lambda:rife('rife426'),'film':film,'gmfss':gmfss,'mezcla':lambda:(lambda a,b,ts:[a*(1-t)+b*t for t in ts]),'repite':lambda:(lambda a,b,ts:[a if t<.5 else b for t in ts])}
if __name__=='__main__':
    sal=B/'res/mov'; sal.mkdir(parents=True,exist_ok=True); dat={k:lee(B/'frag'/k) for k in FR}
    for nom in sys.argv[1:]:
        t0=time.time(); torch.cuda.empty_cache(); torch.cuda.reset_peak_memory_stats(); f=MOD[nom](); res={}
        x=dat['tigre'][:2].to(dev); f(x[:1],x[1:],[.5]); torch.cuda.synchronize(); 
        for k,v in dat.items():
            v=v.to(dev); r=dict(p2=[],s2=[],p3=[],s3=[],peor=[]); t=0; n=0
            for i in range(0,45,3):
                for paso in (2,3):
                    if i+paso>=48: continue
                    ts=[j/paso for j in range(1,paso)]; torch.cuda.synchronize(); c=time.time(); o=f(v[i:i+1],v[i+paso:i+paso+1],ts); torch.cuda.synchronize(); t+=time.time()-c; n+=len(ts)
                    for j,y in enumerate(o):
                        y=y.clamp(0,1); g=v[i+1+j:i+2+j]; a,b=luma(y),luma(g); r[f'p{paso}'].append(psnr(a,b)); r[f's{paso}'].append(ssim(a,b)); r['peor'].append(float(F.avg_pool2d((a-b).abs(),16).max()))
                        if i==21 and paso==2: cv2.imwrite(str(sal/f'{k}_{nom}.png'),(y[0].permute(1,2,0).cpu().numpy()[:,:,::-1]*255).round().astype('u1'))
            res[k]={q:float(np.mean(z)) for q,z in r.items()}; res[k]['s_img']=t/n
        res['media']={c:float(np.mean([res[k][c] for k in FR])) for c in res[FR[0]]}; res['vram']=torch.cuda.max_memory_allocated()/1e9
        (sal/f'{nom}.json').write_text(json.dumps(res,indent=1)); print(f'{nom:9}',{c:round(z,4) for c,z in res['media'].items()},'vram',round(res['vram'],2),'|',{k:round(res[k]['p2'],1) for k in FR},'total',round(time.time()-t0),flush=True); del f
