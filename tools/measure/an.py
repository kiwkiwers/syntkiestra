import os
REC=os.environ.get('REC','/tmp/rec')   # where the recordings and the results are
import os,sys,glob,re,pickle,wave,numpy as np
from multiprocessing import Pool
from scipy.signal import resample_poly
NN={'C':0,'Cs':1,'D':2,'Ds':3,'E':4,'F':5,'Fs':6,'G':7,'Gs':8,'A':9,'As':10,'B':11}
def rd(p):
    w=wave.open(p); n=w.getnchannels(); sw=w.getsampwidth(); b=w.readframes(w.getnframes())
    if sw==2: x=np.frombuffer(b,np.int16)/32768.
    else: q=np.frombuffer(b,np.uint8).reshape(-1,sw); x=(q[:,-1].astype(np.int8).astype(float)*256+q[:,-2])/32768.
    return x.reshape(-1,n).mean(1),w.getframerate()
def track(x,sr,f,hop,per=5,cents=70):
    N=int(2**np.ceil(np.log2(per*sr/f))); N=max(N,512); w=np.hanning(N+1)[:-1]
    y=np.concatenate([np.zeros(N//2),x,np.zeros(N//2+2)]); T=len(x)//hop
    idx=np.arange(T)[:,None]*hop+np.arange(N)[None]
    X0=np.fft.rfft(y[idx]*w); X1=np.fft.rfft(y[idx+1]*w); IF=np.angle(X1*np.conj(X0))*sr/2/np.pi; M=np.abs(X0)
    fc=np.full(T,f,float); conf=np.zeros(T)
    for it in range(3):
        num=np.zeros(T);den=np.zeros(T);tot=np.zeros(T)
        for k in range(1,9):
            if k*f*1.1>sr*.4: break
            b=np.clip(np.round(k*fc*N/sr).astype(int),1,N//2-1); r=np.arange(T)
            # strongest of 3 bins
            m3=np.stack([M[r,b-1],M[r,b],M[r,b+1]],1); j=np.argmax(m3,1); bb=b-1+j; m=M[r,bb]; fi=IF[r,bb]/k
            ok=np.abs(1200*np.log2(np.maximum(fi,1)/fc))<(cents if it==0 else 35)
            g=m*m*k**.5*ok; num+=g*fi; den+=g; tot+=m*m*k**.5
        fc=np.where(den>0,num/np.maximum(den,1e-20),fc); conf=den/np.maximum(tot,1e-20)
    return fc,conf
def harm(x,sr,f0,hop,P=None,Kmax=64,ms=.012,fmax=15500):
    """x straightened by the pitch track f0 (one value per hop): levels of harmonics and of what lies between them"""
    fm=np.median(f0); up=2 if fm*30<sr/2 else 4
    xu=resample_poly(x,up,1); P=P or max(4,int(round(fm*ms))); P+=P%2
    t=np.arange(len(x)); fi=np.interp(t,(np.arange(len(f0))+0.0)*hop,f0); ph=np.cumsum(fi)/sr
    S=int(2**np.ceil(np.log2(sr/fm*1.02))); 
    g=np.arange(0,int(ph[-1]*S)-1)/S; ti=np.interp(g,ph,t)*up; xs=np.interp(ti,np.arange(len(xu)),xu)
    L=P*S; H=max(1,int(round(hop/sr*fm*S))); w=np.hanning(L+1)[:-1]; xs=np.concatenate([np.zeros(L//2),xs,np.zeros(L//2)])
    T=(len(xs)-L)//H
    if T<3: return None
    F=np.lib.stride_tricks.sliding_window_view(xs,L)[::H][:T]*w; X=np.abs(np.fft.rfft(F))*2/w.sum()
    K=min(Kmax,int(fmax/fm),S//2-1); kk=np.arange(1,K+1)*P; A=X[:,kk]; h=P//2; N=np.sqrt(.5*(X[:,kk-h]**2+X[:,np.minimum(kk+h,X.shape[1]-1)]**2))
    tt=np.interp(np.arange(T)*H/S,ph,t)/sr
    return A,N,tt
def one(p):
    try:
        b=os.path.basename(p)[:-4]; q=b.split('_'); m=re.match(r'([A-G]s?)(\d)$',q[1]); note=NN[m.group(1)]+12*(int(m.group(2))+1)
        x,sr=rd(p); x=x-x.mean(); f=440*2**((note-69)/12); hop=int(sr*.004)
        f0,c=track(x,sr,f,hop)
        e=np.sqrt(np.convolve(x*x,np.ones(200)/200,'same'))[::hop][:len(f0)]; good=(c>.5)&(e>.1*e.max())
        if good.sum()<10: return None
        md=np.median(f0[good]); cents=1200*np.log2(md/f)
        i=np.where(good)[0]; fs=np.interp(np.arange(len(f0)),i,f0[i])
        r=harm(x,sr,fs,hop)
        if r is None: return None
        A,N,tt=r
        return dict(name=b,ins=q[0],note=note,dur=q[2],dyn=q[3],tech=q[4],cents=cents,sr=sr,A=(20*np.log10(A+1e-7)).astype(np.float16),N=(20*np.log10(N+1e-7)).astype(np.float16),t=tt.astype(np.float32),f0=fs.astype(np.float32),e=e.astype(np.float32),conf=c.astype(np.float16))
    except Exception as ex: return (p,repr(ex))
if __name__=='__main__':
    ins=sys.argv[1:]
    for i in ins:
        F=sorted(glob.glob(f'{REC}/wav/{i}_*.wav')); F=[f for f in F if f.split('_')[2] in('05','1','15','long') and f.split('_')[4][:-4] in('normal','arco-normal','non-vibrato')]
        with Pool(2) as P: R=P.map(one,F,chunksize=8)
        bad=[r for r in R if not isinstance(r,dict)]; R=[r for r in R if isinstance(r,dict)]
        pickle.dump(R,open(f'{REC}/{i}.pkl','wb')); print(i,len(R),'bad',len(bad),bad[:2],'off-pitch',sum(abs(r['cents'])>60 for r in R),flush=True)
