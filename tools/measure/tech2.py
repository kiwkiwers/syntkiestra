from techfit import *
from scipy.ndimage import uniform_filter1d
def life(r):
    A=r['A'].astype(float); M,N,tot,s=prep(r); a=A[s]; dt=np.median(np.diff(r['t'])); 
    if len(a)<60: return None
    g=a-uniform_filter1d(a,max(3,int(.33/dt)),axis=0); lo=uniform_filter1d(a,max(3,int(.33/dt)),axis=0); lo=lo-lo.mean(0); fst=uniform_filter1d(g,max(1,int(.02/dt)),axis=0)
    ok=M>-55; G=[(0,1),(1,2),(2,4),(4,7),(7,12),(12,24)]
    return [ (np.sqrt((lo[:,x:y][:,ok[x:y]]**2).mean()) if ok[x:y].any() else np.nan, np.sqrt((fst[:,x:y][:,ok[x:y]]**2).mean()) if ok[x:y].any() else np.nan) for x,y in G]
if __name__=='__main__':
    print('unsteadiness of harmonics: slow/fast dB by group 1,2,3-4,5-7,8-12,13-24')
    for i,t in [('violin',None),('violin','non-vibrato'),('violin','con-sord'),('violin','arco-sul-ponticello'),('violin','arco-sul-tasto'),('violin','arco-col-legno-tratto'),('violin','natural-harmonic'),('violin','artificial-harmonic'),('viola','artificial-harmonic'),('viola','natural-harmonic'),('cello','arco-harmonic')]:
        S=steady.load(i)[::7] if t is None else [r for r in R if r['ins']==i and r['tech']==t]
        L=[life(r) for r in S]; L=np.array([l for l in L if l is not None]); m=np.nanmedian(L,0); print('%-7s %-22s n=%d '%(i,t,len(L)),'  '.join('%.1f/%.1f'%tuple(x) for x in m))
    print('harmonics: level of partial 1..10 (dB of total), noise')
    for i,t in [('violin','natural-harmonic'),('violin','artificial-harmonic'),('viola','natural-harmonic'),('viola','artificial-harmonic'),('cello','arco-harmonic'),('double-bass','natural-harmonic')]:
        S=[r for r in R if r['ins']==i and r['tech']==t]
        for lo,hi in((40,72),(72,84),(84,96),(96,120)):
            Q=[prep(r) for r in S if lo<=r['note']<hi]
            if len(Q)<3: continue
            K=min(10,min(len(q[0]) for q in Q)); print('%-11s %-20s %d-%d n=%d'%(i,t,lo,hi,len(Q)),' '.join('%.0f'%x for x in np.median([q[0][:K] for q in Q],0)),'| noise near partials %.0f'%np.median([10*np.log10((10**(q[1][:K]/10)).sum()) for q in Q]))
    print('normal at the same heights')
    for i in('violin','viola'):
        S=norms(i)
        for lo,hi in((72,84),(84,96),(96,104)):
            Q=[q for q in S if lo<=q[0]<hi and .4<q[1]<.7]
            if len(Q)<3: continue
            K=min(10,min(len(q[2]) for q in Q)); print(i,lo,hi,len(Q),' '.join('%.0f'%x for x in np.median([q[2][:K] for q in Q],0)),'| %.0f'%np.median([10*np.log10((10**(q[3][:K]/10)).sum()) for q in Q]))
    # leave-one-out choice of smoothness
    for i,t in [('violin','con-sord'),('violin','arco-sul-ponticello'),('violin','arco-sul-tasto'),('violin','arco-col-legno-tratto'),('french-horn','mute'),('tuba','mute')]:
        P=pairs(i,t); D=[(p['f0'],p['M']-p['m'],((np.maximum(p['M'],p['m'])>-60)&(p['f0']*np.arange(1,len(p['m'])+1)<11000)).astype(float)) for p in P]; o=[]
        for ls,lb in((.6,.6),(.6,.2),(.6,.07),(.2,.2),(.2,.07),(.07,.07)):
            e=[]
            for f in range(5):
                s,b=fit([d for j,d in enumerate(D) if j%5!=f],ls,lb)
                for j,(f0,d,w) in enumerate(D):
                    if j%5==f: q=d-ev(s,b,f0,len(d)); e+=list(q[w>0])
            o.append('%.2f'%np.sqrt(np.mean(np.square(e))))
        z=np.concatenate([d[w>0] for _,d,w in D]); print(i,t,'none %.2f'%np.sqrt(np.mean(z**2)),o)
