import os
REC=os.environ.get('REC','/tmp/rec')   # where the recordings and the results are
# our players through the same analysis as the recordings
import sys,os,subprocess; pass
from an import harm,track,np
from fitD import *; from cmpsrc import ev,pickle
from scipy.io import wavfile
import wander as W
F=pickle.load(open(REC+'/final.pkl','rb')); RG={'violin':(55,100),'viola':(48,91),'cello':(36,81),'double-bass':(28,64),'flute':(60,98),'oboe':(58,91),'clarinet':(50,93),'bassoon':(34,74),'french-horn':(34,77),'trumpet':(52,86),'trombone':(40,77),'tuba':(26,62)}
SEAT={'violin':'v1','viola':'va','cello':'vc','double-bass':'cb','french-horn':'br','trumpet':'tp','trombone':'lb','tuba':'lb','flute':'ww','oboe':'ww','clarinet':'ww','bassoon':'ww'}
SEC=['v1','v2','va','vc','cb','ww','br','tp','lb']; C=63*2**(np.arange(0,16)/2.)
def render(R,ins,mode,dyn,notes,L=1.7,gap=.5,extra='',vel=90,tag=''):
    P=L+gap; f=f'/tmp/ev{tag}{os.getpid()}'; open(f+'.txt','w').write('\n'.join(f'n {.2+P*i:.3f} {.2+P*i+L:.3f} {m} {vel}' for i,m in enumerate(notes)))
    S=(f'soloist=1,in_so={84+INS.index(ins)}' if mode=='solo' else 'arranger=1,zones=2,'+','.join(f'lv_{s}={0.8 if s==SEAT[ins] else 0}' for s in SEC))
    o=subprocess.run([R,f+'.wav','file','48000','256'],env=dict(os.environ,NOTES=f+'.txt',LEN=str(.6+P*len(notes)),SETP=S+f',mix=0,space=0,distance=.05,bleed=0,dyn={dyn},shape=0,idiom=0,foresight=0,breath=0,swell=0,air=.1{extra}'),capture_output=True,text=True)
    sr,x=wavfile.read(f+'.wav'); x=x.astype(float)/(32768. if x.dtype==np.int16 else 1); return x.mean(1) if x.ndim>1 else x,sr,P
def analyse(x,sr,f,sec):
    hop=int(sr*.004); f0,c=track(x,sr,f,hop)
    e=np.sqrt(np.convolve(x*x,np.ones(200)/200,'same'))[::hop][:len(f0)]; g=(c>.5)&(e>.08*e.max())
    if g.sum()<20: return None
    f0=np.full(len(f0),np.median(f0[g])) if sec else np.interp(np.arange(len(f0)),np.where(g)[0],f0[g])
    return harm(x,sr,f0,hop,P=4 if sec else None),f0
if __name__=='__main__':
    R=sys.argv[1]; mode=sys.argv[2]; ds=[float(q) for q in sys.argv[3].split(',')]; who=sys.argv[4].split(',') if len(sys.argv)>4 else INS
    for ins in who:
        lo,hi=RG[ins]; notes=[int(n) for n in np.linspace(lo+2,hi-6,9)]
        if mode=='sect' and ins=='trombone': notes=[46,49,52,55,58,61,64,67,70]
        if mode=='sect' and ins=='tuba': notes=[28,30,32,34,36]
        for d in ds:
            x,sr,P=render(R,ins,mode,d,notes); er=[[] for c in C]; t9=[];bo=[];wd=[]; ab=[]; lv=[]
            for i,m in enumerate(notes):
                y=x[int((.1+P*i)*sr):int((.1+P*(i+1))*sr)]; f=440*2**((m-69)/12); r=analyse(y,sr,f,mode=='sect')
                if r is None: continue
                (A,N,t),f0=r; tot=(A**2).sum(1); st=(t>.75)&(t<1.6); M=10*np.log10((A[st]**2).mean(0)+1e-14); K=len(M); T=ev(F[ins],m,d,f,K)+np.interp(2*np.log2(f*np.arange(1,K+1)/63),np.arange(16),F[ins]['Esolo' if mode=='solo' else 'Esec']); pw=lambda q:10*np.log10((10**(q/10)).sum())
                e=(M-pw(M))-(T-pw(T)); ok=T>T.max()-45; lv.append(pw(M))
                for k in np.where(ok)[0]:
                    c=int(round(2*np.log2(f*(k+1)/63)))
                    if 0<=c<16: er[c].append(e[k])
                ab+=list(np.abs(e[ok])); q=np.sqrt(np.median(tot[st])); a=np.sqrt(tot); on=t[np.argmax(a>.1*q)]; t9.append(1000*(t[np.argmax((t>on)&(a>.9*q))]-on))
                h=[]
                for g in ((0,1),(4,7),(7,12)):
                    if K<g[1]: h.append(np.nan); continue
                    z=np.sqrt((A[:,g[0]:g[1]]**2).sum(1)); h.append(1000*(t[np.argmax((t>on-.01)&(z>.5*np.median(z[st])))]-on))
                bo.append(h); fe=W.feats(20*np.log10(A+1e-7),20*np.log10(N+1e-7).mean(0),st,.004); 
                if fe is not None: wd.append(fe)
            w=np.nanmedian(np.array(wd),0) if wd else np.zeros((7,3)); tw=np.sqrt((w**2).sum(1))
            print('%-11s %.2f err %.1f |'%(ins,d,np.median(ab)),' '.join('%+3.0f'%np.median(q) if len(q)>1 else '  .' for q in er),'| t90 %3.0f half h1 %3.0f h5 %3.0f h8 %3.0f |'%(np.median(t9),*np.nanmedian(np.array(bo),0)),'wander',' '.join('%.1f'%q for q in tw),'| %.1f dB'%np.mean(lv))
