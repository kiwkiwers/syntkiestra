import os
REC=os.environ.get('REC','/tmp/rec')   # where the recordings and the results are
# the accordion of OrchideaSOL, in the format of folk.py
import sys,os; import sol,an,numpy as np,pickle; from multiprocessing import Pool; from fitD import *
KEEP=('N','alt1','alt2','alt3'); D={'pp':.12+.13,'p':.35,'mf':.6,'ff':.93}
def one(f):
    I=sol.info(f); x,sr=sol.rd(f); x=x-x.mean(); x=x[:int(3.0*sr)]; f0=440*2**((I['note']-69)/12); hop=int(sr*.004)
    try:
        t0,c=an.track(x,sr,f0,hop); m=np.median(t0[c>.5]) if (c>.5).sum()>20 else f0; r=an.harm(x,sr,np.full(len(t0),m),hop)
    except Exception: return None
    if r is None: return None
    A,N,t=r; e=np.sqrt((A**2).sum(1)); q=np.percentile(e,80); on=np.argmax(e>.1*q); s=(t>t[on]+.5)&(t<min(t[-1]-.15,t[on]+2.2))
    if s.sum()<40: return None
    M=10*np.log10((A[s]**2).mean(0)+1e-14); Nn=10*np.log10((N[s]**2).mean(0)+1e-14); top=M.max()
    L=20*np.log10(A[s]+1e-7); mv=[]
    from scipy.ndimage import uniform_filter1d as u
    for k in range(min(12,L.shape[1])): z=L[:,k]; z=z-np.polyval(np.polyfit(t[s],z,1),t[s]); l=u(z,125); mv.append((l.std(),(u(z,5)-l).std(),M[k]-Nn[k]))
    return dict(note=I['note'],f=m,d=D[I['dyn']],dyn=I['dyn'],reg=I['string'],M=M-top,Nn=Nn-top,A=A.astype(np.float32),t=t,on=on,s=s,mv=mv)
G=[(0,1),(1,2),(2,4),(4,7),(7,12),(12,20)]; U=np.array([0,.08,.16,.26,.4,.6,.85,1.1,1.5,2.1,3,4.2])
if __name__=='__main__':
    sol.init(); F=[i.filename for i in sol.Z.infolist() if i.filename.endswith('.wav') and i.filename.split('/')[-3:-1]==['Accordion','ordinario']]
    F=[f for f in F if sol.info(f)['string'] in KEEP and sol.info(f)['fix']=='N' and 34<=sol.info(f)['note']<=100]
    with Pool(2,initializer=sol.init) as P: R=[r for r in P.map(one,F,chunksize=8) if r]
    print(len(F),len(R)); T=fit(R,name='accordion',step=7.); lo,hi=36,98
    g=[]; 
    for r in np.linspace(lo,hi,10):
        for d in range(3): q=np.array([np.interp(r,T['RN'],T['D'][:,d,c]) for c in range(16)]); g+=[int(round(10*x)) for x in np.maximum(q-q.max(),-110)]
    B=T['B']; B=B-B[12:84].mean(); ms=[];st=[]
    for d in('pp','mf','ff'):
        for h in range(2):
            Q=[r for r in R if r['dyn']==d and (r['note']<62 if h==0 else r['note']>=62)]; tt=[]
            for r in Q: e=np.sqrt((r['A']**2).sum(1)); q=np.median(e[r['s']]); tt.append(r['t'][r['on']+np.argmax(e[r['on']:]>.9*q)]-r['t'][r['on']])
            t9=max(.012,float(np.median(tt))); ms.append(int(1000*t9)); prev=np.linspace(0,1,12)
            for a,b in G:
                c=[]
                for r in Q:
                    if r['A'].shape[1]<b: continue
                    y=np.sqrt((r['A'][:,a:b]**2).sum(1)); q=np.median(y[r['s']]); c.append(np.interp(U*t9+r['t'][r['on']],r['t'],y/q))
                v=np.clip(np.median(c,0),0,1.6) if len(c)>8 else prev; prev=v; st+=[int(round(100*x)) for x in v]
    print('ms',ms); mv=[(k,m) for r in R for k,m in enumerate(r['mv']) if m[2]>15]
    sl=np.median([m[0] for k,m in mv]); fa=np.median([m[1] for k,m in mv]); at=[np.median([m[0]+m[1] for k,m in mv if a<=k<b] or [sl+fa])/(sl+fa) for a,b in G]; print('moves slow %.2f fast %.2f'%(sl,fa),np.round(at,2))
    os.makedirs(os.environ.get('FOLK','learned'),exist_ok=True); j=lambda v:' '.join('%d'%x for x in v)
    open(os.environ.get('FOLK','learned')+'/accordion.txt','w').write(f'range {lo} {hi} 10\ngrid {j(g)}\nbody {j(np.round(B*10))}\nms {j(ms)}\nstart {j(st)}\nlife {sl:.2f} {fa:.2f} '+' '.join('%.2f'%x for x in at)+'\n'); print('body',np.round(B[::6],1))
    for d in range(3): print(['pp','mf','ff'][d]); print(np.array(g).reshape(10,3,16)[::3,d]//10)
