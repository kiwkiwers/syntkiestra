import os
REC=os.environ.get('REC','/tmp/rec')   # where the recordings and the results are
# short notes: how each stroke rises, how long it holds, how each part of the tone dies away, and how bright it is
import sys
import an,glob,re,numpy as np,pickle
from am import bands
from scipy.signal import find_peaks
def strokes(p):
    b=p.split('/')[-1][:-4]; q=b.split('_'); m=re.match(r'([A-G]s?)(\d)$',q[1]); note=an.NN[m.group(1)]+12*(int(m.group(2))+1); f0=440*2**((note-69)/12)
    x,sr=an.rd(p); x=x-x.mean(); E=bands(x,sr,f0); h=int(sr/1000); E=E[:,::h]; tot=np.sqrt((E**2).sum(0)); L=20*np.log10(tot/tot.max()+1e-6)
    pk,_=find_peaks(L,height=-9,distance=110,prominence=9); O=[]
    for i,c in enumerate(pk):
        s=c
        while s>0 and L[s]>L[c]-20 and c-s<150: s-=1
        e=pk[i+1]-1 if i+1<len(pk) else len(L)-1
        nx=c+np.argmin(L[c:min(e,c+900)]) if e>c+20 else c
        if nx-c<40: continue
        R=20*np.log10(E[:,s:min(len(L),s+700)]/tot[c]+1e-6); O.append((note,q[3],c-s,nx-s,R,20*np.log10(tot[c]/tot.max())))
    return O
def t_drop(l,db,floor=None):
    k=np.argmax(l); j=np.where(l[k:]<l[k]-db)[0]; return j[0] if len(j) else np.nan
if __name__=='__main__':
    for nm in sys.argv[1:] or ['violin_*_arco-spiccato','viola_*_arco-spiccato','cello_*_arco-spiccato','double-bass_*_arco-spiccato','violin_*_arco-staccato','cello_*_arco-staccato','violin_*_arco-martele','violin_*_arco-col-legno-battuto','viola_*_arco-col-legno-battuto','cello_*_arco-col-legno-battuto','violin_*_pizz-normal','viola_*_pizz-normal','double-bass_*_pizz-normal','violin_*_snap-pizz','flute_*_staccato','oboe_*_staccato','clarinet_*_staccato','bassoon_*_staccato','french-horn_*_staccat*','trumpet_*_staccat*','trombone_*_staccat*','tuba_*_staccat*']:
        O=[]
        for p in glob.glob(f'{REC}/wavt/{nm}.wav'):
            try: O+=strokes(p)
            except Exception as ex: print(p,ex)
        if len(O)<3: print(nm,len(O)); continue
        print('%-34s strokes %d, rise(20 dB) %d ms'%(nm,len(O),np.median([o[2] for o in O])))
        for lo,hi in((0,57),(57,72),(72,110)):
            Q=[o for o in O if lo<=o[0]<hi]
            if len(Q)<3: continue
            r=[]
            for b in range(5):
                v=[(t_drop(o[4][b],6),t_drop(o[4][b],20),o[4][b].max()) for o in Q if len(o[4])>b+ (0 if b<4 else 0) and len(o[4])==5]
                r.append('%3.0f/%3.0f(%+.0f)'%tuple(np.nanmedian(np.array(v),0)) if v else '-')
            print('    notes %d-%d n=%d  ms to -6/-20 dB (peak): h1 %s  h2-3 %s  h4-7 %s  h8-20 %s  air %s'%(lo,hi,len(Q),*r))
