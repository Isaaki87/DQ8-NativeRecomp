# SPDX-License-Identifier: Apache-2.0
# Copyright (c) 2026 DQ8 Native Recomp contributors
# Comparacion de modelos de F8, tal como se uso. Espera pesos, fragmentos y codigo de terceros en cache/zing, que ya no esta: reports/INFORME_OPERACION_ALCHEMY_F8.md
# python py/probar.py SALIDA modelo...   mide y guarda tres imagenes por fragmento
import sys,time,json,subprocess; from pathlib import Path
import torch,torch.nn.functional as F,numpy as np,cv2
import modelos as M
B=M.B; dev='cuda'; FR='pueblo cara castillo arpa altar creditos aguila pluma tigre'.split(); W,H=1920,1080
def lee(d): return torch.stack([torch.from_numpy(cv2.imread(str(p))[:,:,::-1].copy()) for p in sorted(Path(d).glob('*.png'))]).permute(0,3,1,2).float()/255
def _k(n,m,a=3):   # matriz de reduccion/ampliacion Lanczos separable, con filtro al reducir
    s=n/m; f=max(s,1); x=(torch.arange(m)+.5)*s-.5; i=torch.arange(n)[None]; t=(i-x[:,None])/f; w=torch.where(t.abs()<a,torch.sinc(t)*torch.sinc(t/a),torch.zeros(())); return (w/w.sum(1,keepdim=True))
def lanczos(x,h,w):
    a=_k(x.shape[-2],h).to(x); b=_k(x.shape[-1],w).to(x); return torch.einsum('hi,...ij,wj->...hw',a,x,b)
Y=torch.tensor([.299,.587,.114]).view(1,3,1,1)
def luma(x): return (x*Y.to(x)).sum(1,keepdim=True)
def psnr(a,b): return float(-10*torch.log10(((a-b)**2).mean().clamp_min(1e-12)))
def ssim(a,b):
    g=torch.exp(-((torch.arange(11.)-5)**2)/4.5); g=(g/g.sum()).to(a); k=(g[:,None]*g[None])[None,None]; c=lambda x:F.conv2d(x,k)
    ma,mb=c(a),c(b); va,vb,cv=c(a*a)-ma**2,c(b*b)-mb**2,c(a*b)-ma*mb; return float((((2*ma*mb+1e-4)*(2*cv+9e-4))/((ma**2+mb**2+1e-4)*(va+vb+9e-4))).mean())
def flujo(lr):
    d=cv2.DISOpticalFlow_create(cv2.DISOPTICAL_FLOW_PRESET_MEDIUM); g=(luma(lr)[:,0]*255).byte().cpu().numpy(); return [(d.calc(g[i+1],g[i],None),d.calc(g[i],g[i+1],None)) for i in range(len(g)-1)]
def lleva(x,f):
    h,w=x.shape[-2:]; f=F.interpolate(torch.from_numpy(f).to(x).permute(2,0,1)[None],size=(h,w),mode='bilinear')[0]; sx,sy=w/512,h/448
    yy,xx=torch.meshgrid(torch.arange(h,device=x.device),torch.arange(w,device=x.device),indexing='ij'); g=torch.stack(((xx+f[0]*sx)*2/(w-1)-1,(yy+f[1]*sy)*2/(h-1)-1),-1)[None]; return F.grid_sample(x,g,align_corners=True,padding_mode='border')
def temporal(o,lr,fl):  # diferencia tras compensar el movimiento, solo donde el propio original es estable
    e=[]
    for i,(b,f) in enumerate(fl):
        r=(luma(lleva(lr[i:i+1].cuda(),b))-luma(lr[i+1:i+2].cuda())).abs()
        if float((r<.02).float().mean())<.5: continue        # corte o cambio brusco
        m=F.interpolate((F.avg_pool2d(r,5,1,2)<.012).float(),size=o.shape[-2:])
        a=luma(lleva(o[i:i+1].cuda().float(),b)); c=luma(o[i+1:i+2].cuda().float()); d=(c-a); d=d-F.avg_pool2d(d,31,1,15); e.append(float((d.abs()*m).sum()/m.sum().clamp_min(1)))
    return float(np.mean(e))*255
def nitidez(o): 
    y=luma(o.cuda().float()); return float((F.conv2d(y,torch.tensor([[[[0,-1.,0],[-1,4,-1],[0,-1,0]]]]).cuda()).abs()).mean())*255
@torch.no_grad()
def corre(nom,x):   # [n,3,h,w] en CPU -> [n,3,4h,4w] en CPU uint8
    if nom in('lanczos','bicubico'): return None
    net,tipo=RED; out=[]
    with torch.autocast('cuda',torch.float16,enabled=not nom.startswith('animesr')):
        if tipo=='imagen':
            for i in range(len(x)): out.append((net(x[i:i+1].cuda()).float().clamp(0,1)*255).round().byte().cpu())
            return torch.cat(out)
        paso=PASO.get(nom,48); sol=0 if paso>=len(x) else 4; i=0
        while i<len(x):
            a=max(0,i-sol); b=min(len(x),i+paso+sol); r=net(x[a:b][None].cuda()); r=r[0] if isinstance(r,torch.Tensor) else r[-1][0]
            out.append((r[i-a:i-a+paso].float().clamp(0,1)*255).round().byte().cpu()); i+=paso; del r; torch.cuda.empty_cache()
        return torch.cat(out)
PASO={'realbasicvsr':24,'bvpp_vsr':12,'bvpp_dec1':16,'bvpp_dec2':16,'bvpp_dec3':16,'bvpp_reds4':24}
def final(nom,r,x,h=H,w=W): return lanczos((x if r is None else r.float()/255).cuda(),h,w).clamp(0,1)
def mitad(k):       # original a 256x224, recomprimido en MPEG-2 con la misma tasa por pixel
    d=B/'frag'/(k+'_m'); 
    if not (d/'047.png').exists():
        d.mkdir(exist_ok=True); ff=str(B/'ffmpeg/ffmpeg.exe'); t=str(B/'frag'/(k+'.m2v'))
        subprocess.run([ff,'-v','error','-y','-framerate','25','-i',str(B/'frag'/k/'%03d.png'),'-vf','scale=256:224:flags=area,format=yuv420p','-c:v','mpeg2video','-b:v','900k','-maxrate','1200k','-bufsize','600k','-g','18','-bf','2',t],check=True)
        subprocess.run([ff,'-v','error','-y','-i',t,'-vf','format=rgb24','-fps_mode','passthrough','-start_number','0',str(d/'%03d.png')],check=True); Path(t).unlink()
    return lee(d)
if __name__=='__main__':
    sal=B/'res'/sys.argv[1]; sal.mkdir(parents=True,exist_ok=True)
    datos=[(k,lee(B/'frag'/k),mitad(k)) for k in FR]; fl={k:flujo(x) for k,x,_ in datos}
    for nom in sys.argv[2:]:
        t0=time.time(); torch.cuda.empty_cache(); torch.cuda.reset_peak_memory_stats()
        RED=(M.FUERA[nom][0]().cuda(),M.FUERA[nom][1]) if nom in M.FUERA else None
        if RED and hasattr(RED[0],'cpu_cache_length'): RED[0].cpu_cache_length=1000
        res={}
        for k,x,m in datos:
            corre(nom,x[:4]) if k==FR[0] and RED else None; torch.cuda.synchronize(); t=time.time(); r=corre(nom,x); torch.cuda.synchronize(); t=time.time()-t
            o=torch.cat([final(nom,None if r is None else r[i:i+8],x[i:i+8]).cpu().half() for i in range(0,48,8)])
            v=torch.cat([lanczos(o[i:i+8].cuda().float(),448,512).cpu() for i in range(0,48,8)])
            rm=corre(nom,m); q=torch.cat([final(nom,None if rm is None else rm[i:i+8],m[i:i+8],448,512).cpu() for i in range(0,48,8)])
            res[k]=dict(s_img=t/48,fiel=psnr(luma(v),luma(x)),color=float((v.mean((2,3))-x.mean((2,3))).abs().mean())*255,temporal=temporal(o,x,fl[k]),nitidez=nitidez(o[::6]),ref_psnr=psnr(luma(q),luma(x)),ref_ssim=ssim(luma(q),luma(x)))
            for i in (10,30,40): cv2.imwrite(str(sal/f'{k}_{i:02d}_{nom}.jpg'),(o[i].permute(1,2,0).float().numpy()[:,:,::-1]*255).round().astype('u1'),[cv2.IMWRITE_JPEG_QUALITY,95,cv2.IMWRITE_JPEG_SAMPLING_FACTOR,cv2.IMWRITE_JPEG_SAMPLING_FACTOR_444])
        res['media']={c:float(np.mean([res[k][c] for k in FR])) for c in res[FR[0]]}; res['vram_gb']=torch.cuda.max_memory_allocated()/1e9
        (sal/f'{nom}.json').write_text(json.dumps(res,indent=1)); print(f'{nom:14}',{c:round(v,4) for c,v in res['media'].items()},'vram',round(res['vram_gb'],2),'total',round(time.time()-t0),flush=True); del RED
