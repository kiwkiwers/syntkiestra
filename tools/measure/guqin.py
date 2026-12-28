# Reports on the guqin of GuqinSonGest: how its strings ring, its vibratos, its slides, and the sound of the sliding finger.
#   ZEN=<folder with guqin/*.wav, the condenser takes, folders joined to the names with +> python3 guqin.py
import sys,glob,os,re; ZEN=os.environ.get('ZEN','.'); sys.path.insert(0,os.path.dirname(os.path.abspath(__file__))); from phrases import *
C=lambda pat:sorted(f for f in glob.glob(ZEN+'/guqin/*.wav') if re.search(pat,os.path.basename(f)))
def base(f):
    x=load(f); e=np.sqrt(np.convolve(x**2,np.ones(480)/480,'same')); a=int(np.flatnonzero(e>.25*e.max())[0]); t=track(x[a+1500:a+1500+SR],55,900,n=4096,h=512)
    if t is None: return None
    p,m,lv=t; k=m>.8
    if k.sum()<5: return None
    return x,a,float(np.median(p[k])),e
def decay(x,a,f0):
    n=8192; h=2048; W=np.hanning(n); L=[]
    for i in range(a+500,min(len(x)-n,a+6*SR),h):
        X=np.abs(np.fft.rfft(x[i:i+n]*W)); f=np.fft.rfftfreq(n,1/SR); L.append([20*np.log10(X[(f>k*f0*.985-4)&(f<k*f0*1.02+4)].max(initial=1e-9)+1e-6) for k in range(1,33)])
    return np.array(L)
def strings():
    for nm,pat in (('open gou hui0',r'rh3\+gou\+hui0'),('open',r'\+o_(up|low)\+'),('pressed',r'\+p_(up|low)\+'),('harmonic',r'\+h_(up|low)\+'),('regular vibrato set','budong')):
        fs=C(pat); print('==',nm,len(fs)); N={}
        for f in fs:
            b=base(f)
            if b is None or not np.isfinite(b[2]): print("   no pitch", os.path.basename(f)) if nm=="open gou hui0" else 0; continue
            x,a,p,e=b; D=decay(x,a,440*2**((p-69)/12)); N.setdefault(round(p),[]).append((D,len(x)/SR-a/SR,20*np.log10(e.max())))
        for p,v in sorted(N.items()):
            m=min(len(d[0]) for d in v); D=np.mean([d[0][:m] for d in v],0); t=np.arange(m)*2048/SR; g=lambda k,a,b:(-60/np.polyfit(t[(t>=a)&(t<b)],D[(t>=a)&(t<b),k-1],1)[0] if ((t>=a)&(t<b)).sum()>4 else np.nan)
            print('  note %d x%d %.1f s, harmonics at the start'%(p,len(v),np.mean([d[1] for d in v])),np.round(D[1,:16]-D[1].max()).astype(int).tolist(),'t60 early',[round(g(k,0,.6),1) for k in (1,2,4,8)],'late',[round(g(k,1,min(4,m*2048/SR)),1) for k in (1,2,4,8)])

def cont(f,n=2048,h=256):
    x=load(f); e=np.sqrt(np.convolve(x**2,np.ones(480)/480,'same')); a=int(np.flatnonzero(e>.25*e.max())[0]); t=track(x[a:],60,900,n=n,h=h); p,m,l=t; p=np.where(m>.75,p,np.nan); return x,a,p,l
def bends():
    for k in ('budong','chengsheng','shenghou','touyin','quanfu'):
        print('==',k)
        for f in C('4vibrato.*'+k):
            x,a,p,l=cont(f); q=np.nanmedian(p[3:9]); u=(p-q)*100; t=np.arange(len(u))*256/SR; 
            s=[int(np.nanmedian(u[i:i+10])) if np.isfinite(u[i:i+10]).any() else None for i in range(0,min(len(u),190*3),19)]
            w=u[(t<3)&np.isfinite(u)]
            print('  %.1f'%q,os.path.basename(f)[12:].replace('_Condenser','')[-34:-4],'cents each 0.1 s',s[:30])
    print('== glissando')
    for f in C('5gliss'):
        x,a,p,l=cont(f); q=np.nanmedian(p[max(0,len(p)//2):len(p)//2+100]); u=(p-q)*100; s=[int(np.nanmedian(u[i:i+6])) if np.isfinite(u[i:i+6]).any() else None for i in range(0,min(len(u),400),9)]
        print('  %.1f'%q,'+'.join(os.path.basename(f).split('+')[1:4]),'every 48 ms',s[:32],'level',np.round(l[2:150:19]-l[2:10].max()).astype(int).tolist())
# what the sliding finger itself sounds like: the noise between the partials while it moves, against the same moment of a still note
def nz(f,t0,t1):
    x=load(f); e=np.sqrt(np.convolve(x**2,np.ones(480)/480,'same')); a=int(np.flatnonzero(e>.25*e.max())[0]); top=20*np.log10(e.max()); out=[]
    y=x[a+int(t0*SR):a+int(t1*SR)]; n=2048; F=np.stack([y[i:i+n]*np.hanning(n) for i in range(0,len(y)-n,512)]); X=np.abs(np.fft.rfft(F,axis=1))**2; fr=np.fft.rfftfreq(n,1/SR)
    for lo in (250,500,1000,2000,3000,4000,6000,8000,12000):
        w=(fr>=lo)&(fr<lo*1.4); out.append(10*np.log10(np.median(np.percentile(X[:,w],20,axis=1))+1e-9)-top)
    return np.round(out).astype(int).tolist()
def finger():
    print('Hz 250 500 1000 2000 3000 4000 6000 8000 12000')
    for k,t0,t1 in (('4vibrato.*budong',.25,.6),('4vibrato.*chengsheng',.25,.6),('gliss.*gou.*\\+cangtou\\+slow',.1,.45),('gliss.*gou.*bucangtou\\+slow',.7,1.2),('4vibrato.*budong',.7,1.2),('gliss.*gou.*\\+cangtou\\+fast',.05,.2),('4vibrato.*budong',.05,.2),('gliss.*tiao.*\\+cangtou\\+slow',.1,.45)):
        R=[nz(f,t0,t1) for f in C(k)]; print(k,t0,t1,len(R),np.median(R,0).tolist(),'most',np.max(R,0).tolist())
if __name__=='__main__': strings(); bends(); finger()
