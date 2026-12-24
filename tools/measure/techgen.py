# The Philharmonia's side of TechData.h: pairs of notes with and without a technique
from techfit import *
import vib,steady
PL=pickle.load(open('pluck.pkl','rb'))
def curve(D,ls,lb,name):
    s,b=fit(D,ls,lb); 
    # judge: what is left, relative to doing nothing
    r0=np.concatenate([d[w>0] for _,d,w in D]); r1=np.concatenate([(d-ev(s,b,f0,len(d)))[w>0] for f0,d,w in D]); print('%-10s n=%d %.1f -> %.1f dB'%(name,len(D),np.sqrt((r0**2).mean()),np.sqrt((r1**2).mean()))); return s,b
def W(M,m,f0,fl=-58): return ((np.maximum(M,m)>fl)&(f0*np.arange(1,len(m)+1)<12000)).astype(float)
def ps(L): 
    O=[]
    for i,t in L: O+=pairs(i,t)
    return [(p['f0'],p['M']-p['m'],W(p['M'],p['m'],p['f0'])) for p in O]
def pl(L,sc={'violin':1,'viola':.86,'cello':.5}):
    O=[]
    for i,t in L:
        S=norms(i)
        for o in PL[i,t]:
            c=[q for q in S if abs(q[0]-o['note'])<=1 and .4<q[1]<.8]
            if not c: continue
            K=min(len(o['M']),min(len(q[2]) for q in c)); m=np.mean([q[2][:K] for q in c],0); O.append((o['f0'],o['M'][:K]-m,W(o['M'][:K],m,o['f0'])))
    return O
C={}
C['SORDINO']=curve(ps([('violin','con-sord')]),.3,.12,'sordino')
C['PONTICELLO']=curve(ps([('violin','arco-sul-ponticello')]),.5,.25,'pont')
C['TASTO']=curve(ps([('violin','arco-sul-tasto')]),.6,.6,'tasto')
C['TREMOLO']=curve(ps([('violin','arco-tremolo')]),.6,.4,'tremolo')
C['LEGNO']=curve(pl([('violin','arco-col-legno-battuto'),('viola','arco-col-legno-battuto')]),.4,.3,'legno')
C['PIZZICATO']=curve(pl([('violin','pizz-normal'),('viola','pizz-normal')]),.4,.3,'pizz')
C['FLUTTER_FLUTE']=curve(ps([('flute','fluttertonguing')]),.5,.4,'flute fl')
C['FLUTTER_REED']=curve(ps([('clarinet','fluttertonguing'),('bassoon','fluttertonguing')]),.5,.4,'reed fl')
C['MUTE_HORN']=curve(ps([('french-horn','mute')]),.3,.12,'horn mute')
C['MUTE_TUBA']=curve(ps([('tuba','mute')]),.3,.12,'tuba mute')

SORD=ps([('violin','con-sord')]); PONT=ps([('violin','arco-sul-ponticello')]); LEGNO=pl([('violin','arco-col-legno-battuto'),('viola','arco-col-legno-battuto')]); PIZZ=pl([('violin','pizz-normal'),('viola','pizz-normal')])
FLFL=ps([('flute','fluttertonguing')]); FLRD=ps([('clarinet','fluttertonguing'),('bassoon','fluttertonguing')]); MHORN=ps([('french-horn','mute')]); MTUBA=ps([('tuba','mute')])
