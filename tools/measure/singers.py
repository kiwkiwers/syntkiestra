# Fits the vocal tracts of the four choir voices to the vowels sung in VocalSet: for every singer and vowel five resonances, their width, the first harmonic,
# the ring of trained men and the brightness of the voice. The medians went into World.h (Tract).
#   ZEN=<folder with vocal/*.wav, named singer+kind+technique+..._vowel.wav> python3 singers.py
import re
from concurrent.futures import ProcessPoolExecutor
from scipy.optimize import least_squares
import numpy as np, subprocess, glob, os, sys, pickle
SR=44100; N=4096; H=1024; W=np.hanning(N)
def load(p):
    r=subprocess.run(['ffmpeg','-loglevel','error','-i',p,'-ac','1','-ar',str(SR),'-f','f32le','-'],capture_output=True).stdout
    return np.frombuffer(r,np.float32).astype(np.float64)
def frames(x):
    if len(x)<N+H: return None
    i=np.arange(0,len(x)-N,H); return np.stack([x[k:k+N] for k in i])
def f0s(F,lo=60,hi=1600):   # normalised autocorrelation with the window's own shape taken out
    n=2*N; X=np.fft.rfft(F*W,n); ac=np.fft.irfft(np.abs(X)**2)[:,:N]; w=np.fft.irfft(np.abs(np.fft.rfft(W,n))**2)[:N]
    ac=ac/(ac[:,:1]+1e-12)/(w/w[0]+1e-3)[None]; a,b=int(SR/hi),int(SR/lo); b=min(b,int(N*.7)); S=ac[:,a:b]
    m=S.max(1); out=np.zeros(len(F)); 
    for k in range(len(F)):
        s=S[k]; t=m[k]*.93; pk=np.flatnonzero((s[1:-1]>=s[:-2])&(s[1:-1]>=s[2:])&(s[1:-1]>=t))
        if len(pk)==0: continue
        i=pk[0]+1; d=s[i-1]-2*s[i]+s[i+1]; out[k]=SR/(a+i+(0.5*(s[i-1]-s[i+1])/d if d else 0))
    return out,m
def harm(F,f0,K=40):
    X=np.abs(np.fft.rfft(F*W,4*N))/W.sum()*2; df=SR/(4*N); A=np.full((len(F),K),np.nan)
    for k in range(len(F)):
        if f0[k]<=0: continue
        for h in range(1,K+1):
            c=f0[k]*h
            if c>SR/2*.95: break
            a=int((c-f0[k]*.25)/df); b=int((c+f0[k]*.25)/df)+1; A[k,h-1]=X[k,a:b].max()
    return A
ZEN=os.environ.get('ZEN','.')
def one(p):
    n=os.path.basename(p); q=n.split('+'); s=q[0].replace('female','f').replace('male','m'); tech=q[2]; v=n[-5]
    x=load(p); F=frames(x)
    if F is None: return None
    r=np.sqrt((F**2).mean(1)); f,m=f0s(F,70,1300); c=1200*np.log2(np.maximum(f,1)); st=np.zeros(len(f),bool)
    for k in range(1,len(f)-1): st[k]=abs(c[k]-c[k-1])<60 and abs(c[k+1]-c[k])<60
    i=np.flatnonzero((r>r.max()*.08)&(m>.93)&st&(f>0))[::2]
    if len(i)==0: return None
    return s,q[1],tech,v,f[i].astype(np.float32),harm(F[i],f[i],40).astype(np.float32),(20*np.log10(r[i]+1e-9)).astype(np.float32)
SEC={'S':(['f1','f2','f3','f4','f6','f7','f9'],60,80),'A':(['f5','f8','f1','f4','f9'],55,72),'T':(['m2','m3','m7','m11','m5'],50,69),'B':(['m1','m4','m6','m8','m10'],40,62)}
def data(sec,v,techs=('straight','vibrato','slow_piano','slow_forte')):
    who,lo,hi=SEC[sec]; out={}
    for s,g,t,vo,f,A,l in R:
        s2=s
        if vo!=v or t not in techs or g not in('scales','arpeggios') or s2 not in who: continue
        n=np.round(69+12*np.log2(f/440)).astype(int)
        for k in range(lo,hi+1,1):
            i=n==k
            if i.sum()>=3: P=np.nan_to_num(A[i])**2; P/=P.sum(1,keepdims=True); out.setdefault((s2,k),[]).append(P.mean(0))
    return {k:np.mean(v,0) for k,v in out.items()}
V='uoaei'; CUR={ # from World.h: oo oh ah eh ee
'S':[[350,780,2650,3750,4900],[470,860,2780,3780,4900],[780,1180,2880,3850,4950],[530,1880,2820,3800,4950],[310,2250,2980,3950,5000]],
'A':[[340,750,2500,3500,4700],[450,820,2650,3500,4700],[730,1120,2720,3550,4700],[500,1720,2680,3500,4700],[300,2050,2780,3700,4800]],
'T':[[335,690,2420,2850,3400],[430,790,2520,2860,3350],[640,1070,2580,2900,3350],[480,1620,2540,2950,3500],[290,1880,2600,3080,3600]],
'B':[[310,600,2280,2680,3150],[400,730,2340,2660,3100],[590,1000,2360,2660,3080],[440,1500,2360,2750,3200],[260,1720,2420,2880,3350]]}
G={'S':(1.15,1080,3.0,0,-5.2),'A':(1.10,1050,2.5,0,-5.3),'T':(1.0,980,0,1.5,-5.6),'B':(1.0,930,0,1.0,-5.7)}
def tract(F,bw,upper,h1,tw,tilt,vi,f0,man,K):
    F=np.array(F,float).copy(); op=min(1,(vi+1)*.5); fol=min(f0*(1.0 if man else 1.04),700 if man else 1080); d=(fol-F[0])/60; F[0]+=60*np.logaddexp(0,d)*op; F[1]=max(F[1],F[0]+170); F[2]=max(F[2],F[1]+350)
    B=[(55+40*(F[0]/1000)**2)*bw,85*bw,125*bw,170*bw,230*bw]; Q=[F[i]/B[i] for i in range(5)]; F=list(F)
    for i in range(5,9): F.append(F[4]+upper*(i-4)); Q.append(F[-1]/((260+90*(i-4))*bw))
    F=np.array(F);Q=np.array(Q); k=np.arange(1,K+1); r=(k[:,None]*f0/F[None])**2; p=np.prod((1-r)**2+r/Q[None]**2,1); hz=k*f0; db=-10*np.log10(np.maximum(p,1e-12))+tw*np.exp(-((hz-3000)/520)**2); db-=np.maximum(0,hz-7000)*.0022; db[0]+=h1; return db+tilt*np.log2(k)
def fit(sec,who):
    man=sec in 'TB'; D={vi:{k:P for (s,k),P in data(sec,v).items() if s==who} for vi,v in enumerate(V)}; obs=[]
    for vi in D:
        for n,P in D[vi].items():
            f0=440*2**((n-69)/12); K=min(40,int(9000/f0)); db=10*np.log10(P[:K]+1e-6); obs.append((vi,f0,K,db))
    if len(obs)<12: return None
    c=np.array(CUR[sec],float); g=G[sec]
    def unpack(x): return c*np.exp(x[:25].reshape(5,5)), g[0]*np.exp(x[25]), g[1], x[26], x[27], x[28]
    def res(x):
        F,bw,up,h1,tw,tilt=unpack(x); r=[]
        for vi,f0,K,db in obs:
            m=tract(F[vi],bw,up,h1,tw,tilt,vi,f0,man,K); m-=10*np.log10((10**(m/10)).sum()); w=np.where(np.maximum(m,db)<-46,.1,1.)*(1/np.sqrt(np.arange(1,K+1)))**.5; r.append(w*(np.maximum(m,-50)-np.maximum(db,-50)))
        pr=np.r_[x[:25]*np.tile([14,14,22,22,22],5),x[25]*6,(x[26]-g[2])*.6,(x[27]-g[3])*.4,(x[28]-g[4])*.8]; return np.concatenate(r+[pr*2.2])
    x0=np.zeros(29); x0[26:]=[g[2],g[3],g[4]]; e0=np.sqrt(np.mean(res(x0)**2)); s=least_squares(res,x0,loss='soft_l1',f_scale=6,max_nfev=60); return unpack(s.x),e0,np.sqrt(np.mean(res(s.x)**2)),len(obs)
if __name__=='__main__':
    with ProcessPoolExecutor(2) as ex: R=[r for r in ex.map(one,sorted(glob.glob(ZEN+'/vocal/*.wav')),chunksize=16) if r]
    out={}
    for sec in SEC:
        L=[]
        for w in SEC[sec][0]:
            r=fit(sec,w)
            if r is None: print(sec,w,'too little'); continue
            (F,bw,up,h1,tw,tilt),e0,e1,n=r; L.append((F,bw,h1,tw,tilt)); print(sec,w,n,'%.1f -> %.1f dB'%(e0,e1),'bw %.2f h1 %.1f twang %.1f tilt %.1f'%(bw,h1,tw,tilt),np.round(F[:,:3]).astype(int).tolist(),flush=True)
        F=np.array([l[0] for l in L]); m=np.median(F,0); out[sec]=(m,[np.median([l[i] for l in L]) for i in (1,2,3,4)]); print('==',sec,np.round(m/10).astype(int)*10,'bw h1 twang tilt',np.round(out[sec][1],2),'spread %',np.round(100*np.std(np.log(F/m),0).mean(0),1))
