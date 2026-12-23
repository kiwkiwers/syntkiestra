import os
REC=os.environ.get('REC','/tmp/rec')   # where the recordings and the results are
import sys; 
from steady import *
from scipy.signal import welch
G=[(1,1),(2,2),(3,4),(5,8),(9,14),(15,24)]
def feats(A,Nn,s,dt):
    """per harmonic group: std of the level in dB (trend removed) in three speed ranges, and of what all harmonics share"""
    Z=A[s]; M=10*np.log10((10**(Z/10)).mean(0)); ok=(M>Nn+12)&(M>M.max()-42); n=len(Z)
    if n<90: return None
    x=np.arange(n); out=[]; w=10**(M/20); tot=10*np.log10((10**(Z/10)).sum(1)); tr=lambda y:y-np.polyval(np.polyfit(x,y,1),x)
    def bands(y):
        y=tr(y); F=np.abs(np.fft.rfft(y*np.hanning(n)))**2; f=np.fft.rfftfreq(n,dt); c=2/(n*np.sum(np.hanning(n)**2)); return [np.sqrt(F[(f>=a)&(f<b)].sum()*c) for a,b in ((0.5,3.5),(3.5,8),(8,30))]
    out.append(bands(tot))
    for a,b in G:
        K=[k for k in range(a-1,min(b,len(M))) if ok[k]]
        out.append(list(np.sqrt(np.mean([np.square(bands(np.clip(Z[:,k],M[k]-25,None))) for k in K],0))) if K else [np.nan]*3)
    return np.array(out)
if __name__=='__main__':
    print('%-12s %-5s %s'%('','','share of slow / vibrato speed / fast movement in dB, whole tone then harmonics '+' '.join('%d-%d'%g for g in G)))
    for i in INS:
        R=[r for r in load(i) if r['L']>.9]
        for nm,a,b in (('soft',0,.35),('mid',.35,.8),('loud',.8,1)):
            X=[feats(r['A'],r['Nn'],r['s'],.004) for r in R if a<=r['d']<b]; X=[x for x in X if x is not None]
            if len(X)<8: continue
            m=np.nanmedian(np.array(X),0); print('%-12s %-5s n%3d '%(i,nm,len(X)),' | '.join('%.1f %.1f %.1f'%tuple(q) for q in m))
