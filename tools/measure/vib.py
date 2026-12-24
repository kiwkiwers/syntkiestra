# vibrato: rate, width, how it moves the loudness, by height and loudness; and when it begins
import sys
import pickle,numpy as np,steady
from scipy.signal import butter,sosfiltfilt
def one(r):
    f=1200*np.log2(np.maximum(r['f0'],1)/np.median(r['f0'])).astype(float); a,b=int(r['t'][r['a']]/.004),int(r['t'][min(r['b'],len(r['t']))-1]/.004); f=f[a:b]
    if len(f)<220: return None
    s=butter(2,[2.5,9.5],'band',fs=250,output='sos'); y=sosfiltfilt(s,f); n=len(y); mid=y[int(.35*n):int(.9*n)]
    S=np.abs(np.fft.rfft(mid*np.hanning(len(mid)),8192)); fr=np.fft.rfftfreq(8192,1/250); k=(fr>3)&(fr<9); rate=fr[k][np.argmax(S[k])]; conc=S[k].max()**2/np.sum(S[(fr>2.5)&(fr<9.5)]**2)*len(mid)/8192*3; ext=np.sqrt(2)*mid.std()
    # amplitude in step with it
    tot=r['tot'][r['a']:r['b']]; tt=r['t'][r['a']:r['b']]; T=np.interp(np.arange(n)*.004+r['t'][r['a']],tt,tot); z=sosfiltfilt(s,T); zz=z[int(.35*n):int(.9*n)]; am=np.sqrt(2)*zz.std()
    e=np.sqrt(np.convolve(y*y,np.ones(60)/60,'same')); th=np.where(e>.6*np.median(e[int(.4*n):int(.9*n)]))[0]; onset=th[0]*4 if len(th) else np.nan
    return r['note'],r['d'],rate,ext,am,onset
if __name__=='__main__':
    for i in steady.INS:
        O=[o for o in (one(r) for r in steady.load(i)) if o]; A=np.array(O); 
        if len(A)<10: print(i,len(A)); continue
        vb=A[:,3]>4; print('%-11s n=%d with vibrato %.0f%%'%(i,len(A),100*vb.mean()))
        V=A[vb]
        if len(V)<12: continue
        q=np.percentile(V[:,0],[0,33,67,100])
        for a,b in zip(q[:-1],q[1:]):
            s=[]
            for lo,hi in((0,.35),(.35,.65),(.65,1)):
                Z=V[(V[:,0]>=a)&(V[:,0]<=b)&(V[:,1]>=lo)&(V[:,1]<hi)]; s.append('%.1f Hz %2.0f c %.1f dB (%d)'%(*np.median(Z[:,2:5],0),len(Z)) if len(Z)>2 else '-')
            print('    %3d-%3d'%(a,b),' | '.join(s))
        print('    onset ms',np.nanpercentile(V[:,5],[25,50,75]).round())
