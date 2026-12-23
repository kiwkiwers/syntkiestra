import os
REC=os.environ.get('REC','/tmp/rec')   # where the recordings and the results are
import sys; 
from fitD import *
O=pickle.load(open(REC+'/other.pkl','rb')); T=pickle.load(open(REC+'/tables.pkl','rb'))
def prep(r):
    A=r['A'];t=r['t'];tot=10*np.log10((10**(A/10)).sum(1)); mx=np.percentile(tot,97); g=tot>mx-10; e=np.where(np.diff(np.r_[0,g.astype(int),0]))[0].reshape(-1,2);a,b=max(e,key=lambda q:q[1]-q[0]);L=t[b-1]-t[a]
    s=(t>t[a]+min(.25,.35*L))&(t<t[b-1]-min(.15,.3*L)); r['s']=s; r['a']=a;r['b']=b;r['tot']=tot;r['L']=L;r['on']=t[np.argmax(tot>mx-30)]
    r['M']=10*np.log10((10**(A[s]/10)).mean(0)); r['Nn']=10*np.log10((10**(r['N'][s]/10)).mean(0)); r['f']=np.median(r['f0'])
    m=re.search(r'_v(\d)',r['name']); r['d']={'1':.3,'2':.6,'3':.9}.get(m.group(1),.95) if m else (.42 if '-mp' in r['name'] else .92 if '-ff' in r['name'] else .65); return r
import re
def ev(t,note,d,f,K):
    lk=np.log2(KN); jr,ur=hat(np.array([float(note)]),t['RN']); jd,ud=hat(np.array([d]),DN); a=0
    for x,wx in((jr[0],1-ur[0]),(jr[0]+1,ur[0])):
        for z,wz in((jd[0],1-ud[0]),(jd[0]+1,ud[0])): a=a+wx*wz*t['D'][x,z]
    k=np.arange(1,K+1); return np.interp(np.log2(k),lk,a)+np.interp(np.log2(k*f/50)*12,np.arange(len(BF)),t['B'])
CMP={'violin':['v_violin','v_violins','s_violins1','s_violins2'],'viola':['v_viola','s_violas'],'cello':['v_celli','s_celli'],'double-bass':['v_bass','s_basses'],'flute':['v_flute','s_flutes'],'oboe':['v_oboe','s_oboes'],'clarinet':['v_clarinet','s_clarinets'],'bassoon':['v_bassoon','s_bassoons'],'french-horn':['v_horn','s_hornsmp','s_hornsff'],'trumpet':['v_trumpet','s_trumpets'],'trombone':['v_trombone','s_trombones'],'tuba':['v_tuba','s_tuba']}
if __name__=='__main__':
    C=63*2**(np.arange(0,16)/2.); print(' '*22,' '.join('%5d'%c for c in C))
    for i,S in CMP.items():
        for s in S:
            X=[prep(r) for r in O[s]]; acc=[[] for c in C]; ab=[]
            for r in X:
                M=r['M']; K=len(M); m=ev(T[i],r['note'],r['d'],r['f'],K); ok=(M>r['Nn']+3)&(M>M.max()-55); 
                pw=lambda q:10*np.log10((10**(q/10)).sum()); e=(M-pw(M))-(m-pw(m)); f=r['f']*np.arange(1,K+1)
                for a in range(K):
                    if ok[a]:
                        c=int(round(2*np.log2(f[a]/63))); 
                        if 0<=c<len(C): acc[c].append(e[a])
                ab+=list(np.abs(e[ok&(m-pw(m)>-35)]))
            print('%-11s %-11s'%(i,s),' '.join('%+5.1f'%np.median(q) if len(q)>3 else '    .' for q in acc),'| med abs %.1f'%np.median(ab))
