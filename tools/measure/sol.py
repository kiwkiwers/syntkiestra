import os
REC=os.environ.get('REC','/tmp/rec')   # where the recordings and the results are
# The techniques of OrchideaSOL (Ircam): every note against the same instrument, note, string and loudness played in the ordinary way
import sys,os
import an,re,io,pickle,wave,numpy as np
from multiprocessing import Pool
from solzip import inner
NN={'C':0,'C#':1,'D':2,'D#':3,'E':4,'F':5,'F#':6,'G':7,'G#':8,'A':9,'A#':10,'B':11}
Z=None
def init(): global Z; Z=inner()
def rd(name):
    w=wave.open(io.BytesIO(Z.read(name))); n=w.getnchannels(); sw=w.getsampwidth(); b=w.readframes(w.getnframes())
    if sw==2: x=np.frombuffer(b,np.int16)/32768.
    else: q=np.frombuffer(b,np.uint8).reshape(-1,sw); x=(q[:,-1].astype(np.int8).astype(float)*65536+q[:,-2].astype(float)*256+q[:,-3])/8388608.
    return x.reshape(-1,n).mean(1),w.getframerate()
def info(name):
    q=name.split('/'); b=q[-1][:-4]; ins,tech=q[-3],q[-2]; p=b.split('-'); m=re.match(r'^([A-G]#?)(\d)$',p[2])
    return dict(name=b,ins=ins,tech=tech,note=NN[m.group(1)]+12*(int(m.group(2))+1) if m else None,dyn=p[3],string=p[4],fix=p[5] if len(p)>5 else 'N')
def one(name):
    try:
        I=info(name)
        if I['note'] is None: return None
        x,sr=rd(name); x=x-x.mean(); x=x[:int(5.5*sr)]
        if I['tech'].startswith('art_') : pass
        out=None
        for tr in (0,12,24,-12):
            nt=I['note']+tr; f=440*2**((nt-69)/12)
            if f>5000: continue
            hop=int(sr*.004); f0,c=an.track(x,sr,f,hop); e=np.sqrt(np.convolve(x*x,np.ones(200)/200,'same'))[::hop][:len(f0)]; good=(c>.5)&(e>.1*e.max())
            if good.sum()<10: 
                if tr==0 and 'harm' not in I['tech']: break
                continue
            out=(nt,f0,c,e,good); break
        if out is None: return dict(I,fail=True)
        nt,f0,c,e,good=out; f=440*2**((nt-69)/12); md=np.median(f0[good]); i=np.where(good)[0]; fs=np.interp(np.arange(len(f0)),i,f0[i]); r=an.harm(x,sr,fs,hop)
        if r is None: return dict(I,fail=True)
        A,N,t=r; P=A**2; tot=10*np.log10(P.sum(1)+1e-14); mx=np.percentile(tot,95); g=tot>mx-12; ed=np.where(np.diff(np.r_[0,g.astype(int),0]))[0].reshape(-1,2); a,b=max(ed,key=lambda q:q[1]-q[0]); L=b-a; s=slice(a+int(.15*L),max(a+int(.15*L)+3,b-int(.15*L)))
        M=10*np.log10(P[s].mean(0)+1e-14); Nn=10*np.log10((N[s]**2).mean(0)+1e-14); T=10*np.log10((10**(M/10)).sum()); w=(f0>0)&good
        # fast movement of the level (flutter, tremolo), 3 ms resolution
        h2=int(sr*.003); k=np.hanning(2*h2+1); k/=k.sum(); en=np.sqrt(np.convolve(x*x,k,'same'))[::h2]; ta=int(t[a]*sr/h2); tb=int(t[min(b,len(t)-1)]*sr/h2); q=en[ta+int(.15*(tb-ta)):tb-int(.15*(tb-ta))]
        am=None
        if len(q)>120:
            z=np.log(np.maximum(q,1e-7)); z=z-np.convolve(np.pad(z,(50,50),'edge'),np.ones(101)/101,'valid')[:len(z)]; F=np.abs(np.fft.rfft(z*np.hanning(len(z)),8192)); fr=np.arange(len(F))*(sr/h2)/8192; bd=(fr>5)&(fr<60); pk=fr[bd][np.argmax(F[bd])]; am=(float(pk),float(8.686*z.std()))
        return dict(I,note=nt,f0=md,cents=1200*np.log2(md/f),M=M-T,N=Nn-T,level=T,am=am,sec=float((t[b-1]-t[a])),band=None)
    except Exception as ex: return dict(name=name,err=repr(ex))
WANT={'ordinario','ordinario_high_register','sul_ponticello','sul_ponticello_tremolo','sul_tasto_tremolo','tremolo','col_legno_tratto','artificial_harmonic','flatterzunge','flatterzunge_stopped','stopped','brassy','bisbigliando','discolored_fingering','ordinario_closed','ordinario_open','aeolian_and_ordinario','harmonic_fingering','flatterzunge_closed','flatterzunge_open'}
if __name__=='__main__':
    init(); L=[i.filename for i in Z.infolist() if i.filename.endswith('.wav') and '/Keyboards/' not in i.filename and '/PluckedStrings/' not in i.filename and 'Sax' not in i.filename]; L=[n for n in L if n.split('/')[-2] in WANT]; print(len(L),flush=True)
    with Pool(2,init) as P: R=P.map(one,L,chunksize=16)
    ok=[r for r in R if r and 'M' in r]; print('good',len(ok),'failed',sum(1 for r in R if r and 'fail' in r),'errors',[r for r in R if r and 'err' in r][:3]); pickle.dump(ok,open(REC+'/sol.pkl','wb'))
