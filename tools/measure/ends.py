import os
REC=os.environ.get('REC','/tmp/rec')   # where the recordings and the results are
# how a held note ends: when the bow stops or the breath, which part of the tone goes first
import sys
import an,glob,re,numpy as np
from am import bands
from multiprocessing import Pool
def one(p):
    try:
        b=p.split('/')[-1][:-4]; q=b.split('_'); m=re.match(r'([A-G]s?)(\d)$',q[1]); note=an.NN[m.group(1)]+12*(int(m.group(2))+1); f0=440*2**((note-69)/12)
        x,sr=an.rd(p); E=bands(x,sr,f0); h=int(sr/500); E=E[:,::h]; tot=np.sqrt((E**2).sum(0)); L=20*np.log10(tot+1e-7); md=np.median(L[L>L.max()-15]); 
        i=np.where(L>md-6)[0][-1]
        if i>len(L)-60: return None
        pre=E[:,max(0,i-60):max(1,i-25)].mean(1); R=20*np.log10(E[:,i-25:i+350]/pre[:,None]+1e-5); lv=20*np.log10(pre/np.sqrt((pre**2).sum())+1e-6)
        T=[]
        for g in range(5):
            r=R[g]; j=np.where(r<-3)[0]; j=j[j>0]; k=np.where(r<-20)[0]; fl=r[-40:].mean()
            a=j[0] if len(j) else np.nan; c=k[0] if len(k) and fl<-24 else np.nan; T.append((a*2-50,c*2-50))
        return q[0],note,q[3],np.array(T),lv
    except Exception as e: return None
if __name__=='__main__':
    for i in 'violin viola cello double-bass flute oboe clarinet bassoon french-horn trumpet trombone tuba'.split():
        F=[f for f in glob.glob(f'{REC}/wav/{i}_*normal.wav') if f.split('_')[2] in('05','1','15')]
        with Pool(2) as P: O=[o for o in P.map(one,F,chunksize=16) if o]
        ns=np.array([o[1] for o in O]); q=np.percentile(ns,[0,33,67,100])
        for a,b in zip(q[:-1],q[1:]):
            Q=[o for o in O if a<=o[1]<=b]; print('%-11s %3d-%3d n=%3d'%(i,a,b,len(Q)),'  '.join('%s %3.0f..%3.0f'%(l,*np.nanmedian([o[3][g] for o in Q if o[4][g]>-45] or [[np.nan]*2],0)) for g,l in enumerate(('h1','h2-3','h4-7','h8+','air'))))
