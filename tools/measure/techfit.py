import os
import sys
import pickle,numpy as np,steady,collections
R=pickle.load(open(os.environ.get('REC','/tmp/rec')+'/tech.pkl','rb')); NORM={}
def prep(r):
    A=r['A'].astype(float); N=r['N'].astype(float); t=r['t']; tot=10*np.log10((10**(A/10)).sum(1)); mx=np.percentile(tot,95); g=tot>mx-12; e=np.where(np.diff(np.r_[0,g.astype(int),0]))[0].reshape(-1,2); a,b=max(e,key=lambda q:q[1]-q[0]); L=b-a
    s=slice(a+int(.15*L),max(a+int(.15*L)+3,b-int(.15*L))); M=10*np.log10((10**(A[s]/10)).mean(0)); Nn=10*np.log10((10**(N[s]/10)).mean(0)); T=10*np.log10((10**(M/10)).sum()); return M-T,Nn-T,tot,s
KN=np.array([1,2,3,4,5,6,7,8,10,12,16,20,26,34,44,64.]); FC=50*2**(np.arange(0,26)/3)
def hat(x,g):
    x=np.clip(x,g[0],g[-1]); j=np.clip(np.searchsorted(g,x)-1,0,len(g)-2); u=(x-g[j])/(g[j+1]-g[j]); return j,u
def fit(D,lam_s=.6,lam_b=.6):
    """D: list of (f0, delta[k], weight[k]) -> s at knots, b at third octaves"""
    rows=[];y=[];nS=len(KN);nB=len(FC)
    for f0,d,w in D:
        k=np.arange(1,len(d)+1); j,u=hat(np.log2(k),np.log2(KN)); jb,ub=hat(np.log2(k*f0),np.log2(FC))
        for i in range(len(d)):
            if w[i]<=0: continue
            r=np.zeros(nS+nB); r[j[i]]+=1-u[i]; r[j[i]+1]+=u[i]; r[nS+jb[i]]+=1-ub[i]; r[nS+jb[i]+1]+=ub[i]; rows.append(r*w[i]); y.append(d[i]*w[i])
    n=len(D)**.5
    for o,m,l in((0,nS,lam_s),(nS,nB,lam_b)):
        for i in range(m-2): r=np.zeros(nS+nB); r[o+i]=1;r[o+i+1]=-2;r[o+i+2]=1; rows.append(r*l*3*n); y.append(0)
        for i in range(m): r=np.zeros(nS+nB); r[o+i]=.12*l*n; rows.append(r); y.append(0)
    x=np.linalg.lstsq(np.array(rows),np.array(y),rcond=None)[0]; return x[:nS],x[nS:]
def ev(s,b,f0,K):
    k=np.arange(1,K+1); j,u=hat(np.log2(k),np.log2(KN)); jb,ub=hat(np.log2(k*f0),np.log2(FC)); return s[j]*(1-u)+s[j+1]*u+b[jb]*(1-ub)+b[jb+1]*ub
def norms(i):
    if i not in NORM: 
        NORM[i]=[(r['note'],r['d'],r['M']-10*np.log10((10**(r['M']/10)).sum()),r['Nn']-10*np.log10((10**(r['M']/10)).sum())) for r in steady.load({'english-horn':'oboe'}.get(i,i))]
    return NORM[i]
def pairs(i,t,dn=1,octave=0):
    O=[]
    for r in R:
        if r['ins']!=i or r['tech']!=t or abs(r['cents'])>70: continue
        M,N,_,_=prep(r); d=steady.DY[r['dyn']]; S=norms(i); c=[(abs(q[0]-r['note'])*.5+abs(q[1]-d)*6,q) for q in S if abs(q[0]-r['note'])<=dn and abs(q[1]-d)<.25]
        if not c: continue
        c.sort(key=lambda z:z[0]); c=[q for _,q in c[:6]]; K=min(len(M),min(len(q[2]) for q in c)); m=np.mean([q[2][:K] for q in c],0); nn=np.mean([q[3][:K] for q in c],0)
        O.append(dict(note=r['note'],d=d,f0=440*2**((r['note']-69)/12),M=M[:K],N=N[:K],m=m,n=nn))
    return O
if __name__=='__main__':
    for i,t in [('violin','con-sord'),('violin','arco-sul-ponticello'),('violin','arco-sul-tasto'),('violin','arco-tremolo'),('violin','arco-col-legno-tratto'),('violin','non-vibrato'),('violin','molto-vibrato'),('viola','molto-vibrato'),('viola','non-vibrato'),('violin','arco-au-talon'),('flute','fluttertonguing'),('clarinet','fluttertonguing'),('bassoon','fluttertonguing'),('english-horn','fluttertonguing'),('french-horn','mute'),('tuba','mute')]:
        P=pairs(i,t)
        if not P: print(i,t,'no pairs'); continue
        D=[(p['f0'],p['M']-p['m'],((np.maximum(p['M'],p['m'])>-65)&(p['f0']*np.arange(1,len(p['m'])+1)<12000)).astype(float)) for p in P]
        # against the normal level: tone relative so remove mean offset by strong partials via total power
        s,b=fit(D); r0=[];r1=[]
        for (f0,d,w) in D: e=d-ev(s,b,f0,len(d)); r0+=list(d[w>0]); r1+=list(e[w>0])
        Nz=np.array([10*np.log10((10**(p['N'][:20]/10)).sum())-10*np.log10((10**(p['n'][:20]/10)).sum()) for p in P])
        print('%-9s %-22s n=%d  before %.1f after %.1f dB  noise %+.1f (sd %.1f)'%(i,t[:22],len(P),np.std(r0),np.std(r1),np.median(Nz),Nz.std()))
        print('   by harmonic',' '.join('%+.0f'%x for x in s)); print('   by freq   ',' '.join('%d:%+.0f'%(f,x) for f,x in list(zip(FC,b))[4::2]))
