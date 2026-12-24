import os
REC=os.environ.get('REC','/tmp/rec')   # where the recordings and the results are
# additive noise of held notes: long windows, halfway between the harmonics. dB under the tone, whole and by third-octave pairs
import sys; from sev import *
import sol
FB=[160,250,400,630,1000,1600,2500,4000,6300,10000]
def noise(x,sr,f):
    """x: a held note without its start. returns total (dB under the tone) and spectrum of the noise"""
    n=int(2**np.floor(np.log2(min(len(x),.75*sr)))); w=np.blackman(n); S=[]
    for a in range(0,len(x)-n+1,n//2): S.append(np.abs(np.fft.rfft(x[a:a+n]*w))**2)
    if not S: return None
    P=np.mean(S,0)/(w**2).sum(); fr=np.fft.rfftfreq(n,1/sr); df=fr[1]
    # where the tone really is
    b=(fr>f*.97)&(fr<f*1.03); f=fr[b][np.argmax(P[b])]; 
    # refine on a high harmonic
    for k in (4,8): 
        if k*f<4000: b=(fr>k*f*.99)&(fr<k*f*1.01); f=fr[b][np.argmax(P[b])]/k
    tone=P[(fr>f*.5)&(fr<12000)].sum()*df; hz=[];v=[]
    for k in range(1,int(12000/f)):
        c=(k+.5)*f; b=(fr>c-.14*f)&(fr<c+.14*f); 
        if b.sum()<3: continue
        hz.append(c); v.append(np.exp(np.log(P[b]+1e-30).mean())*1.78)   # (mean of the logarithm: robust; 2.5 dB under the mean)
    hz=np.array(hz);v=np.array(v)
    if len(hz)<3: return None
    B=[]
    for c in FB:
        g=(hz>=c/1.26)&(hz<c*1.26); B.append(10*np.log10(v[g].mean()*c*.46/tone+1e-12) if g.any() else np.nan)
    g=10*np.log10(np.trapezoid(np.interp(np.arange(100,12000,20),hz,v),dx=20)/tone+1e-12); return g,B
if __name__=='__main__':
    sol.init(); F=collections.defaultdict(list)
    for i in sol.Z.infolist():
        if i.filename.endswith('.wav'): q=i.filename.split('/'); F[q[-3],q[-2]].append(i.filename)
    res={}
    for ins in INM:
        lo,hi=evl.RG[INM[ins]]
        for dy,D in(('pp',.25),('mf',.6),('ff',.93)):
            L=[f for f in F[ins,'ordinario'] if f'-{dy}-' in f and sol.info(f)['note'] and lo<=sol.info(f)['note']<=hi]; L=L[::max(1,len(L)//30)]; S=[]
            for f in L:
                x,sr=sol.rd(f); e=np.abs(x); on=np.argmax(e>.1*e.max()); y=x[on+int(.6*sr):on+int(2.4*sr)]
                if len(y)<sr: continue
                q=noise(y,sr,440*2**((sol.info(f)['note']-69)/12)); 
                if q: S.append([q[0]]+q[1])
            res[ins,dy]=np.nanmedian(np.array(S),0); ns=sorted({sol.info(f)['note'] for f in L})[::3]; out='%-12s %s theirs %4.0f | %s'%(ins,dy,res[ins,dy][0],' '.join('%4.0f'%v for v in res[ins,dy][1:])); print(out)
            for R in sys.argv[1:]:
                x,sr,P=render(R,INM[ins],'solo',D,ns,L=2.6,extra=',vib=0,air=.25',tag='nz'); O=[]
                for i,m in enumerate(ns):
                    q=noise(x[int((.2+P*i+.6)*sr):int((.2+P*i+2.4)*sr)],sr,440*2**((m-69)/12)); 
                    if q: O.append([q[0]]+q[1])
                o=np.nanmedian(np.array(O),0); print('%15s ours   %4.0f | %s'%('',o[0],' '.join('%4.0f'%v for v in o[1:])),flush=True)
    pickle.dump(res,open(REC+'/nz.pkl','wb'))
