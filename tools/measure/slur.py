import os
REC=os.environ.get('REC','/tmp/rec')   # where the recordings and the results are
import sys; 
from trk import *
from multiprocessing import Pool
def one(p):
    b=os.path.basename(p)[:-4]; q=b.split('_'); x,sr=rd(p); lo,hi=RANGE[q[0]]; r=yin(x,sr,lo,hi,int(sr*.003))
    if r is None: return []
    f,ap,t=r; seg,m,e=steps(f,ap,t,x,sr); out=[]; dt=t[1]-t[0]
    for (a0,a1,n1),(b0,b1,n2) in zip(seg[:-1],seg[1:]):
        if (b0-a1)*dt>.2: continue
        d=n2-n1
        if abs(d)>13 or (abs(d)<.7 and abs(d)>.4): continue
        if abs(d)<.7: continue
        md=(n1+n2)/2; z=np.arange(max(a0,a1-int(.05/dt)),min(b1,b0+int(.05/dt))+1); s=(m[z]-md)*np.sign(d); c=np.where((s[1:]>0)&(s[:-1]<=0))[0]
        if not len(c): continue
        i=z[0]+c[0]+1; tm=t[i]
        # pitch: 10 to 90 %, only samples with a clear pitch
        w=np.arange(max(0,i-45),min(len(t),i+45)); y=(m[w]-n1)/d; 
        g10=w[np.where((y<.12)&(w<=i))[0][-1]] if ((y<.12)&(w<=i)).any() else i; g90=w[np.where((y>.88)&(w>=i))[0][0]] if ((y>.88)&(w>=i)).any() else i
        f1=440*2**((np.median(m[max(a0,a1-25):a1-5+1])-69)/12) if a1-a0>12 else 440*2**((n1-69)/12); f2=440*2**((np.median(m[b0+5:min(b1,b0+30)])-69)/12) if b1-b0>12 else 440*2**((n2-69)/12)
        W=int(max(.020,3.2/min(f1,f2))*sr); H=int(.004*sr); ks=[(1,k*f1) for k in range(1,60) if k*f1<3000]+[(2,k*f2) for k in range(1,60) if k*f2<3000]
        n=np.arange(W)/sr; win=np.hanning(W); C=np.concatenate([[np.cos(2*np.pi*fr*n)*win,np.sin(2*np.pi*fr*n)*win] for _,fr in ks]); G=C@C.T; G+=np.eye(len(G))*.02*np.trace(G)/len(G); GI=np.linalg.inv(G)
        F1=[fr for s_,fr in ks if s_==1];F2=[fr for s_,fr in ks if s_==2]; sep=1.6*sr/W
        clean=np.array([min(abs(fr-o) for o in (F2 if s_==1 else F1))>sep for s_,fr in ks]); who=np.array([s_ for s_,_ in ks])
        if not (clean&(who==1)).any() or not (clean&(who==2)).any(): continue
        T=np.arange(-140,181,4)/1000; E1=[];E2=[];ET=[];EH=[]
        for u in T:
            j=int((tm+u)*sr)-W//2
            if j<0 or j+W>len(x): E1.append(np.nan);E2.append(np.nan);ET.append(np.nan);EH.append(np.nan);continue
            y=x[j:j+W]*win; c=GI@(C@y); a2=c[::2]**2+c[1::2]**2; E1.append(a2[clean&(who==1)].sum()); E2.append(a2[clean&(who==2)].sum()); 
            S=np.abs(np.fft.rfft(y,4096))**2; fr=np.fft.rfftfreq(4096,1/sr); ET.append(S.sum()); EH.append(S[(fr>4*np.sqrt(f1*f2))].sum())
        E1,E2,ET,EH=map(np.array,(E1,E2,ET,EH))
        if np.isnan(ET).any(): continue
        pre=T<-.09;post=T>.12; E1=E1/np.median(E1[pre]);E2=E2/np.median(E2[post])
        lin=lambda E:(lambda a,b:a+(b-a)*np.clip((T+.06)/.12,0,1))(np.log(np.median(E[pre])+1e-14),np.log(np.median(E[post])+1e-14))
        out.append(dict(b=b,ins=q[0],tech=q[4],n1=n1,n2=n2,d=d,glide=(g90-g10)*dt*1000,E1=E1,E2=E2,L=10*np.log10(ET+1e-14)-lin(ET)*4.3429,LH=10*np.log10(EH+1e-14)-lin(EH)*4.3429,T=T,W=W/sr))
    return out
if __name__=='__main__':
    F=[p for p in sorted(glob.glob(REC+'/wav/*phrase*')) if os.path.basename(p).split('_')[0] in RANGE and os.path.basename(p)[:-4].split('_')[4] in('legato','arco-legato','tongued-slur','nonlegato','arco-detache','tenuto','arco-tenuto')]
    with Pool(2) as P: R=[o for r in P.map(one,F,chunksize=2) for o in r]
    pickle.dump(R,open(REC+'/slurs.pkl','wb')); print(len(R))
