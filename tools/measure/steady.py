import os
REC=os.environ.get('REC','/tmp/rec')   # where the recordings and the results are
import pickle,numpy as np
INS='violin viola cello double-bass flute oboe clarinet bassoon french-horn trumpet trombone tuba'.split()
DY={'molto-pianissimo':.05,'pianissimo':.12,'piano':.30,'mezzo-piano':.42,'mezzo-forte':.56,'forte':.76,'fortissimo':.95}
def load(i):
    R=pickle.load(open(f'{REC}/{i}.pkl','rb')); O=[]
    for r in R:
        if abs(r['cents'])>70 or r['dyn'] not in DY or r['tech']=='non-vibrato': continue
        A=r['A'].astype(float); t=r['t']; tot=10*np.log10((10**(A/10)).sum(1)); mx=np.percentile(tot,97)
        i0=np.argmax(tot>mx-30); g=tot>mx-10
        # the longest run that is loud
        e=np.where(np.diff(np.r_[0,g.astype(int),0]))[0].reshape(-1,2); a,b=max(e,key=lambda q:q[1]-q[0])
        r.update(A=A,N=r['N'].astype(float),tot=tot,on=t[i0],a=a,b=b); L=t[b-1]-t[a]
        s=(t>t[a]+min(.18,.35*L))&(t<t[b-1]-min(.15,.3*L)); r['s']=s; r['L']=L
        if s.sum()<15: continue
        r['M']=10*np.log10((10**(A[s]/10)).mean(0)); r['Nn']=10*np.log10((10**(r['N'][s]/10)).mean(0)); r['f']=np.median(r['f0'][a//1:b] if b<=len(r['f0']) else r['f0']); r['d']=DY[r['dyn']]
        O.append(r)
    return O
