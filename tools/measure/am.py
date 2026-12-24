import sys
import an,glob,numpy as np
from scipy.signal import butter,sosfiltfilt,find_peaks
def bands(x,sr,f0):
    e=[]; 
    for lo,hi in((.7,1.5),(1.5,3.5),(3.5,8),(8,20)):
        a,b=lo*f0,min(hi*f0,16000)
        if a>12000: break
        s=butter(3,[a,b],'band',fs=sr,output='sos'); y=sosfiltfilt(s,x); r=butter(2,55,fs=sr,output='sos'); e.append(np.sqrt(np.maximum(sosfiltfilt(r,y*y),1e-14)))
    s=butter(3,[9000,15000],'band',fs=sr,output='sos'); y=sosfiltfilt(s,x); e.append(np.sqrt(np.maximum(sosfiltfilt(butter(2,55,fs=sr,output='sos'),y*y),1e-14)))
    return np.array(e)
def go(pat,lo,hi):
    O=[]
    for p in sorted(glob.glob(pat)):
        b=p.split('/')[-1][:-4]; q=b.split('_'); import re; m=re.match(r'([A-G]s?)(\d)$',q[1]); note=an.NN[m.group(1)]+12*(int(m.group(2))+1); f0=440*2**((note-69)/12)
        x,sr=an.rd(p); E=bands(x,sr,f0); tot=np.sqrt((E**2).sum(0)); g=tot>.25*np.percentile(tot,95); ii=np.where(g)[0]; 
        if len(ii)<sr*.4: continue
        a,bb=ii[0]+int(.08*sr),ii[-1]-int(.08*sr); h=int(sr/500); L=20*np.log10(E[:,a:bb:h]+1e-9); T=20*np.log10(tot[a:bb:h]+1e-9); n=len(T)
        if n<150: continue
        T0=T-np.convolve(T,np.ones(151)/151,'same'); S=np.abs(np.fft.rfft(T0*np.hanning(n),16384)); f=np.fft.rfftfreq(16384,1/500); k=(f>lo)&(f<hi); r=f[k][np.argmax(S[k])]; conc=S[k].max()/np.median(S[k])
        # cycle average aligned on the dips
        d,_=find_peaks(-T0,distance=int(500/r*.6)); per=500/r; C=[]
        iv=np.diff(d); 
        for u,v in zip(d[:-1],d[1:]):
            if .6*per<v-u<1.6*per: C.append(np.array([np.interp(np.linspace(u,v,24),np.arange(n),l) for l in L]))
        if len(C)<4: continue
        C=np.array(C); C-=C.max(2,keepdims=True); c=np.median(C,0); O.append((note,q[3],r,conc,np.std(iv)/np.mean(iv),c))
    return O
if __name__=='__main__':
    for nm,pat,lo,hi in[('tremolo violin','wavt/violin_*_arco-tremolo.wav',5,20),('tremolo viola','wavt/viola_*_arco-tremolo.wav',5,20),('tremolo cello','wavt/cello_*_arco-tremolo.wav',5,20),('tremolo bass','wavt/double-bass_*_arco-tremolo.wav',5,20),('flutter flute','wavt/flute_*_fluttertonguing.wav',15,40),('flutter clarinet','wavt/clarinet_*_fluttertonguing.wav',15,40),('flutter bassoon','wavt/bassoon_*_fluttertonguing.wav',15,40),('flutter horn-eng','wavt/english-horn_*_fluttertonguing.wav',15,40),('flutter trumpet','wavt/trumpet_*_fluttertonguing.wav',15,40),('flutter trombone','wavt/trombone_*_fluttertonguing.wav',15,40)]:
        O=go(pat,lo,hi)
        if not O: print(nm,'-'); continue
        print('%-17s n=%d rate %.1f (%.1f..%.1f) Hz, unevenness %.2f'%(nm,len(O),np.median([o[2] for o in O]),min(o[2] for o in O),max(o[2] for o in O),np.median([o[4] for o in O])))
        for b,l in enumerate(('h1','h2-3','h4-7','h8-20','noise 9-15k')):
            c=[o[5][b] if b<len(o[5])-1 else o[5][-1] for o in O if len(o[5])>b]
            if l.startswith('noise'): c=[o[5][-1] for o in O]
            if c: print('   %-11s'%l,' '.join('%4.0f'%x for x in np.median(c,0)))
