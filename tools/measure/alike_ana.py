import sys,pickle,glob,os; sys.path[:0]=['/tmp/rec','.']; import numpy as np; from newins import NM; from phrases import track
from multiprocessing import Pool
SR=48000; FC=np.array([63*2**(i/3) for i in range(24)]); N=8192; F=np.fft.rfftfreq(N,1/SR); W=[(F>=c/2**(1/6))&(F<c*2**(1/6)) for c in FC]; H=np.hanning(N)
def spec(y):
    fr=[y[i:i+N]*H for i in range(0,max(1,len(y)-N+1),2048)]; fr=[f if len(f)==N else np.zeros(N) for f in fr] or [np.zeros(N)]
    return (np.abs(np.fft.rfft(np.array(fr),axis=1))**2).mean(0)
def onset(y):
    e=np.sqrt(np.convolve(y**2,np.ones(240)/240,'same')); return max(0,int(np.flatnonzero(e>e.max()*.03)[0])-240)   # (players come in a little apart)
def feat(y,k):
    a=onset(y); y=np.r_[y,np.zeros(SR)]; f0=440*2**((k-69)/12); o={}
    P=spec(y[a:a+N]); b=np.array([P[w].sum() for w in W]); o['early']=10*np.log10(b/b.sum()+1e-9)
    P=spec(y[a+int(.7*SR):a+int(1.9*SR)]); b=np.array([P[w].sum() for w in W]); o['mid']=10*np.log10(b/b.sum()+1e-9)
    T=P.sum(); nz=[]
    for lo,hi in ((700,1500),(1500,3000),(3000,6000),(6000,12000)):
        r=np.abs(((F/f0+.5)%1)-.5); w=(F>lo)&(F<hi)&(r>.3); nz.append(10*np.log10(P[w].mean()*((F>lo)&(F<hi)).sum()/T+1e-9) if w.any() else -90)
    o['noise']=np.array(nz)
    q=1200; e=np.sqrt(np.convolve(y**2,np.ones(q)/q,'same')); L=20*np.log10(e/e.max()+1e-6); o['env']=np.r_[L[a:a+int(.3*SR):960],L[a+int(.3*SR):a+int(1.9*SR):4800]]
    t=np.flatnonzero(L>-3)[0]; s=np.flatnonzero(L[:t+1]>-20)[0]; o['att']=(t-s)/48; o['lev']=10*np.log10(T+1e-12); return o
def pitch(y,k):
    f0=440*2**((k-69)/12); a=onset(y)
    try: p,m,l=track(y[a:a+int(1.95*SR)],max(40,f0*.6),f0*1.7)
    except Exception: return None
    if len(p)<100: return None
    u=(p-k)*100; ok=m>.8; h=256/SR; v=u[int(.8/h):]; g=ok[int(.8/h):]
    if g.sum()<60: return None
    x=np.where(g,v,np.median(v[g])); x=x-np.median(x); X=np.abs(np.fft.rfft(x*np.hanning(len(x)),4096)); f=np.fft.rfftfreq(4096,h); w=(f>2.5)&(f<9); d=np.clip(x,-300,300)
    s=np.median(u[int(.04/h):int(.09/h)]); return np.array([f[w][X[w].argmax()],np.percentile(d,90)-np.percentile(d,10),s,np.mean(np.abs(u[ok])>80)])
def one(i):
    d=pickle.load(open(f'/tmp/red/{i}.pkl','rb')); r={t:{k:feat(y,k) for k,y in d[t].items()} for t in ('p','m','f','m2')}; h=[pitch(y,k) for k,y in d['own'].items()]; h=[x for x in h if x is not None]; r['hab']=np.median(h,0) if h else None; return i,r
if __name__=='__main__':
    ids=sorted(int(os.path.basename(f)[:-4]) for f in glob.glob('/tmp/red/[0-9]*.pkl')); 
    with Pool(2) as p: A=dict(p.imap(one,ids,chunksize=4))
    pickle.dump(A,open('/tmp/red/A.pickle','wb')); print(len(A))
