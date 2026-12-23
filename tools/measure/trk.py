import os
REC=os.environ.get('REC','/tmp/rec')   # where the recordings and the results are
import sys; 
from an import rd,np
import glob,os,pickle
def yin(x,sr,lo,hi,hop,W=None):
    """difference function pitch, window = W seconds + longest lag"""
    tm=int(sr/lo)+2; w=int((W or 0.010)*sr); w=max(w,int(sr/hi*2)); T=(len(x)-w-tm)//hop
    if T<5: return None
    N=int(2**np.ceil(np.log2(w+tm*1+w))); idx=np.arange(T)[:,None]*hop
    A=x[idx+np.arange(w)[None]]; B=x[idx+np.arange(w+tm)[None]]
    c=np.fft.irfft(np.conj(np.fft.rfft(A,N))*np.fft.rfft(B,N))[:,:tm]
    cs=np.concatenate([np.zeros((T,1)),np.cumsum(B*B,1)],1); e=cs[:,w:w+tm]-cs[:,:tm]; d=np.maximum(e[:,:1]+e-2*c,0)
    cm=d[:,1:]*np.arange(1,tm)/np.maximum(np.cumsum(d[:,1:],1),1e-12); cm=np.concatenate([np.ones((T,1)),cm],1)
    f=np.zeros(T);ap=np.ones(T); l0=int(sr/hi)
    for t in range(T):
        q=cm[t]; b=np.where(q[l0:]<.15)[0]
        if len(b): 
            j=l0+b[0]
            while j+1<tm and q[j+1]<q[j]: j+=1
        else: j=l0+int(np.argmin(q[l0:]))
        if 1<=j<tm-1:
            a0,a1,a2=d[t][j-1:j+2]; den=a0-2*a1+a2; s=.5*(a0-a2)/den if den>0 else 0; f[t]=sr/(j+np.clip(s,-1,1))
        else: f[t]=sr/max(j,1)
        ap[t]=q[j]
    return f,ap,(np.arange(T)*hop+(w+tm*0)/2)/sr
RANGE={'violin':(180,2800),'viola':(120,1800),'cello':(60,1100),'double-bass':(36,420),'flute':(240,2400),'oboe':(220,1700),'clarinet':(140,1800),'bassoon':(55,700),'french-horn':(50,800),'trumpet':(150,1200),'trombone':(60,800),'tuba':(38,420),'saxophone':(130,900),'cor':(150,1000)}
def steps(f,ap,t,x,sr,minst=.09):
    """stable notes and the moves between them"""
    m=69+12*np.log2(np.maximum(f,20)/440); e=np.array([np.sqrt(np.mean(x[max(0,int(q*sr)-256):int(q*sr)+256]**2)+1e-14) for q in t]); ok=(ap<.35)&(e>.03*e.max())
    dt=t[1]-t[0]; n=len(m); seg=[]; i=0; W=int(.05/dt)
    # median pitch over 70 ms; a note is a stretch where it stays within 0.6 of a semitone
    from scipy.ndimage import median_filter
    ms=median_filter(m,2*W//2+1)
    while i<n:
        if not ok[i]: i+=1; continue
        j=i; c=ms[i]; 
        while j+1<n and abs(ms[j+1]-np.median(ms[i:j+1][-int(.25/dt):]))<.55 and (e[j+1]>.02*e.max()): j+=1
        if (j-i)*dt>=minst: seg.append((i,j,np.median(m[i:j+1][ap[i:j+1]<.4]) if (ap[i:j+1]<.4).any() else c)); 
        i=j+1
    return seg,m,e
if __name__=='__main__':
    for p in sorted(glob.glob(REC+'/wav/*phrase*'))[::1]:
        b=os.path.basename(p)[:-4]; q=b.split('_')
        if q[0] not in RANGE or q[4] not in ('legato','arco-legato','tongued-slur'): continue
        x,sr=rd(p); lo,hi=RANGE[q[0]]; r=yin(x,sr,lo,hi,int(sr*.003)); seg,m,e=steps(*r,x,sr)
        print('%-52s %4.1fs '%(b,len(x)/sr),' '.join('%.1f(%d)'%(s[2],(s[1]-s[0])*3) for s in seg))
