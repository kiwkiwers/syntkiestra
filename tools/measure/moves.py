import os
REC=os.environ.get('REC','/tmp/rec')   # where the recordings and the results are
# how a held note moves: pitch, loudness and single harmonics, by speed; theirs (ordinary) and ours without vibrato
import sys; from nz import *
import an
BD=((.4,1),(1,2.5),(2.5,4),(4,7.5),(7.5,14),(14,30))
def bw(y,dt):
    n=len(y); x=np.arange(n); y=y-np.polyval(np.polyfit(x,y,1),x); G=np.abs(np.fft.rfft(y*np.hanning(n)))**2; fr=np.fft.rfftfreq(n,dt); k=2/(n*(np.hanning(n)**2).sum()); return [np.sqrt(G[(fr>=a)&(fr<b)].sum()*k) for a,b in BD]
def mv(x,sr,f):
    hop=int(sr*.004); f0,c=an.track(x,sr,f,hop,per=6); e=np.sqrt(np.convolve(x*x,np.ones(200)/200,'same'))[::hop][:len(f0)]; g=(c>.5)&(e>.08*e.max())
    if g.sum()<300: return None
    fs=np.interp(np.arange(len(f0)),np.where(g)[0],f0[g]); r=an.harm(x,sr,fs,hop)
    if r is None: return None
    A,N,t=r; T=(A**2).sum(1); a=np.sqrt(T); on=np.argmax(a>.1*np.percentile(a,85)); s=slice(on+150,min(len(T)-25,on+700)); n=s.stop-s.start
    if n<350: return None
    cents=1200*np.log2(fs[s.start:s.stop]/np.median(fs[s])); L=20*np.log10(A[s]+1e-7); M=10*np.log10((A[s]**2).mean(0)); Nn=10*np.log10((N[s]**2).mean(0)+1e-14); tot=10*np.log10(T[s])
    H=[[],[],[]]
    for k in range(A.shape[1]):
        if M[k]>Nn[k]+14 and M[k]>M.max()-38: H[0 if k<3 else 1 if k<8 else 2].append(bw(np.clip(L[:,k],M[k]-20,None)-tot+tot.mean(),.004))
    return [bw(cents,.004),bw(tot,.004)]+[np.median(h,0) if h else [np.nan]*6 for h in H]
if __name__=='__main__':
    sol.init(); F=collections.defaultdict(list)
    for i in sol.Z.infolist():
        if i.filename.endswith('.wav'): q=i.filename.split('/'); F[q[-3],q[-2]].append(i.filename)
    print('speeds',BD); RS={}
    for ins in INM:
        lo,hi=evl.RG[INM[ins]]
        for dy,D in(('pp',.25),('mf',.6),('ff',.93)):
            L=[f for f in F[ins,'ordinario'] if f'-{dy}-' in f and sol.info(f)['note'] and lo<=sol.info(f)['note']<=hi]; L=L[::max(1,len(L)//24)]; S=[]
            for f in L:
                x,sr=sol.rd(f); q=mv(x[:int(4*sr)],sr,440*2**((sol.info(f)['note']-69)/12)); 
                if q: S.append(q)
            s=np.nanmedian(np.array(S,float),0); RS[ins,dy]=s; ns=sorted({sol.info(f)['note'] for f in L})[::3]
            print('%-12s %s'%(ins,dy)); O=[]
            for R in sys.argv[1:]:
                x,sr,P=render(R,INM[ins],'solo',D,ns,L=3.4,extra=',vib=0,air=.25',tag='mv'); O=[mv(x[int((.1+P*i)*sr):int((.1+P*(i+1))*sr)],sr,440*2**((m-69)/12)) for i,m in enumerate(ns)]; ZZ=[z for z in O if z]
                if not ZZ: continue
                o=np.nanmedian(np.array(ZZ,float),0)
                for j,b in enumerate(('pitch cents','loudness dB','harm 1-3','harm 4-8','harm 9+')): print('     %-12s theirs %s | ours %s'%(b,' '.join('%4.1f'%v for v in s[j]),' '.join('%4.1f'%v for v in o[j])),flush=True)
    pickle.dump(RS,open(REC+'/mv.pkl','wb'))
