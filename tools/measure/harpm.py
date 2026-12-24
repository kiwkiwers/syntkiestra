import os
REC=os.environ.get('REC','/tmp/rec')   # where the recordings and the results are
# the harp of OrchideaSOL: strength of every partial just after the pluck, and how long each rings
import sys; import sol,numpy as np,pickle,collections
from scipy.signal import get_window
def meas(y,sr,f,K=48):
    on=np.argmax(np.abs(y)>.08*np.abs(y).max()); y=y[on:]; K=min(K,int(min(15000,.45*sr)/f))
    # stretch: from a long window over the first half second
    W=int(min(len(y),max(.5*sr,12*sr/f))); Z=np.abs(np.fft.rfft(y[:W]*get_window('blackman',W),4*W)); fr=sr/(4*W); 
    def peak(c,w): a=max(1,int((c-w)/fr)); b=int((c+w)/fr)+1; i=a+np.argmax(Z[a:b]); return i*fr,Z[i]
    f0=peak(f,f*.04)[0]; best=(0,0,f0)
    for B in np.r_[0,np.geomspace(1e-5,2e-3,40)]:
        s=0
        for k in range(1,min(K,16)+1): s+=np.log(peak(k*f0*np.sqrt((1+B*k*k)/(1+B)),.012*f0)[1]+1e-9)
        if s>best[0] or best[0]==0: best=(s,B,f0)
    B=best[1]; fk=[peak(k*f0*np.sqrt((1+B*k*k)/(1+B)),.25*f0)[0] for k in range(1,K+1)]
    # each partial through its own window (4-6 periods)
    P=int(max(.03*sr,5*sr/f0)); w=get_window('hann',P); w=w/w.sum(); hop=max(1,P//4); n=max(1,min((len(y)-P)//hop,int(6*sr)//hop)); t=(np.arange(n)*hop+P/2)/sr; T=np.arange(P)/sr
    A=np.zeros((n,K)); nb=np.zeros((n,K))
    X=np.stack([y[i*hop:i*hop+P]*w for i in range(n)])
    for k in range(K): A[:,k]=2*np.abs(X@np.exp(-2j*np.pi*fk[k]*T)); nb[:,k]=2*np.abs(X@np.exp(-2j*np.pi*(fk[k]+.5*f0)*T))
    L=20*np.log10(A+1e-7); N=20*np.log10(nb+1e-7); start=10*np.log10((10**(L[(t<max(.09,P/sr*1.5))]/10)).mean(0)); fast=np.full(K,np.nan); slow=np.full(K,np.nan)
    for k in range(K):
        fl=np.median(L[-max(3,n//8):,k])+6; g=(L[:,k]>max(fl,L[:,k].max()-45)); e=np.argmin(g) if not g.all() else n; e=max(e,0)
        if e<6: continue
        z=L[:e,k];tt=t[:e]; h=max(4,int(np.argmax(z<z[0]-10)) or e); 
        s=np.polyfit(tt[:h],z[:h],1)[0]; fast[k]=-60/s if s<-.5 else 60
        if e-h//2>8: s=np.polyfit(tt[h//2:],z[h//2:],1)[0]; slow[k]=-60/s if s<-.5 else 60
    return dict(f=f0,B=B,start=start,noise=np.median(N[:3],0),fast=fast,slow=slow)
if __name__=='__main__':
    sol.init(); R=[]
    for i in sol.Z.infolist():
        q=i.filename.split('/')
        if not i.filename.endswith('.wav') or q[-3]!='Harp' : continue
        I=sol.info(i.filename)
        if q[-2]!='ordinario' or not I['note']: continue
        y,s2=sol.rd(i.filename); r=meas(np.asarray(y,float),s2,440*2**((I['note']-69)/12)); r.update(note=I['note'],dyn=I['dyn']); R.append(r)
    pickle.dump(R,open(REC+'/harp.pkl','wb')); print(len(R),collections.Counter(r['dyn'] for r in R),min(r['note'] for r in R),max(r['note'] for r in R))
    for r in sorted(R,key=lambda r:(r['dyn'],r['note'])):
        if r['note']%7==0: print(r['dyn'],r['note'],'B %.1e'%r['B'],'cents %+d'%round(1200*np.log2(r['f']/440)-100*(r['note']-69)),'start',np.round(r['start'][:14]-r['start'].max()).astype(int),'fast',np.round(r['fast'][:8],1),'slow',np.round(r['slow'][:8],1))
