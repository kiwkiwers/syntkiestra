import os
REC=os.environ.get('REC','/tmp/rec')   # where the recordings and the results are
# plucked and struck strings against the bowed one: the tone just after the stroke, and how each part dies away
from techfit import *
import an,glob,re
from multiprocessing import Pool
def one(p,nt=None):
    try:
        x,sr=an2rd(p); x=x-x.mean(); b=p.split('/')[-1].rsplit('.',1)[0]
        if nt is None:
            q=b.split('_'); m=re.match(r'([A-G]s?)(\d)$',q[1]); note=an.NN[m.group(1)]+12*(int(m.group(2))+1); ins=q[0]
        else: note=nt; ins='x'
        f=440*2**((note-69)/12); e=np.sqrt(np.convolve(x*x,np.ones(88)/88,'same')); pk=np.argmax(e[:int(1.5*sr)]); on=pk
        while on>0 and e[on]>.1*e[pk]: on-=1
        y=x[max(0,on-int(.03*sr)):on+int(2.6*sr)]; hop=int(sr*.004); f0,c=an.track(y,sr,f,hop,per=6); st=int(.05*sr/hop); md=np.median(f0[st:st+int(.15*sr/hop)]); 
        if abs(1200*np.log2(md/f))>80: return None
        r=an.harm(y,sr,np.full(len(f0),md),hop,P=max(4,int(round(md*.02))))
        if r is None: return None
        A,N,t=r; t=t-.03; L=20*np.log10(A+1e-7); w=(t>.012)&(t<.05); M=10*np.log10((10**(L[w]/10)).mean(0)); T=10*np.log10((10**(M/10)).sum())
        # decay: straight line from 20 ms to where it is lost
        t60=[]
        for k in range(min(24,L.shape[1])):
            l=L[:,k]; fl=np.median(l[-30:]) if len(l)>60 else -140; a=np.where((t>.02)&(l>max(fl+8,l[(t>.0)&(t<.06)].max()-28)))[0]
            if len(a)<8: t60.append(np.nan); continue
            br=np.where(np.diff(a)>4)[0]; a=a[:br[0]+1] if len(br) else a
            if len(a)<8 or t[a[-1]]-t[a[0]]<.025: t60.append(np.nan); continue
            s=np.polyfit(t[a],l[a],1)[0]; t60.append(-60/s if s<-5 else np.nan)
        return dict(ins=ins,note=note,f0=md,M=M-T,t60=np.array(t60),name=b)
    except Exception as ex: return None
def an2rd(p):
    if open(p,'rb').read(4)==b'RIFF': return an.rd(p)
    import subprocess; r=subprocess.run(['ffmpeg','-v','error','-i',p,'-ac','1','-ar','44100','-f','f32le','-'],capture_output=True); return np.frombuffer(r.stdout,np.float32).astype(float),44100
def group(t60):
    G=[(0,1),(1,3),(3,7),(7,20)]; return [np.nanmedian(t60[a:b]) if np.isfinite(t60[a:b]).any() else np.nan for a,b in G]
if __name__=='__main__':
    S={}
    for i,t in(('violin','pizz-normal'),('viola','pizz-normal'),('double-bass','pizz-normal'),('violin','arco-col-legno-battuto'),('viola','arco-col-legno-battuto'),('cello','arco-col-legno-battuto'),('double-bass','arco-col-legno-battuto')):
        F=sorted(glob.glob(f'wavt/{i}_*_{t}.wav'))
        with Pool(2) as P: O=[o for o in P.map(one,F) if o]
        S[i,t]=O
        if len(O)<4: print(i,t,len(O)); continue
        n=np.array([o['note'] for o in O]); print(i,t,len(O))
        for a,b in((0,45),(45,57),(57,69),(69,81),(81,110)):
            Q=[o for o in O if a<=o['note']<b]
            if len(Q)<3: continue
            print('   %d-%d n=%d  T60 h1 %.2f  h2-3 %.2f  h4-7 %.2f  h8+ %.2f s | tone %s'%(a,b,len(Q),*np.nanmedian([group(o['t60']) for o in Q],0),' '.join('%.0f'%x for x in np.median([o['M'][:12] for o in Q if len(o['M'])>=12] or [[0]],0))))
    import os
    for d in ('1st Violins','Violas','Celli','Basses'):
        F=[f for f in sorted(glob.glob(f'{REC}/sso/Sonatina Symphonic Orchestra/Samples/{d}/*piz*'))]
        O=[]
        for f in F:
            m=re.search(r'([a-gA-G])(#?)(\d)',os.path.basename(f).rsplit('-',1)[-1]); 
            if not m: continue
            nt=dict(c=0,d=2,e=4,f=5,g=7,a=9,b=11)[m.group(1).lower()]+(1 if m.group(2) else 0)+12*(int(m.group(3))+1)
            for tr in(0,12,-12):
                o=one(f,nt+tr)
                if o: O.append(o); break
        S[d,'pizz']=O; print(d,len(F),len(O))
        for a,b in((0,45),(45,57),(57,69),(69,81),(81,110)):
            Q=[o for o in O if a<=o['note']<b]
            if len(Q)<2: continue
            print('   %d-%d n=%d  T60 h1 %.2f  h2-3 %.2f  h4-7 %.2f  h8+ %.2f s | tone %s'%(a,b,len(Q),*np.nanmedian([group(o['t60']) for o in Q],0),' '.join('%.0f'%x for x in np.median([o['M'][:12] for o in Q if len(o['M'])>=12] or [[0]],0))))
    pickle.dump(S,open('pluck.pkl','wb'))
