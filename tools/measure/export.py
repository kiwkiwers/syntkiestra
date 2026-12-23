import os
REC=os.environ.get('REC','/tmp/rec')   # where the recordings and the results are
import sys; 
from fitD import *; from cmpsrc import *
import re
RG={'violin':(55,100),'viola':(48,91),'cello':(36,81),'double-bass':(28,64),'flute':(60,98),'oboe':(58,91),'clarinet':(50,93),'bassoon':(34,74),'french-horn':(34,77),'trumpet':(52,86),'trombone':(40,77),'tuba':(26,62)}
SRC={ # solo sources with weights, section sources with weights (the Philharmonia player counts 1)
'violin':([('v_violin',.7)],[('v_violins',1),('s_violins1',1),('s_violins2',1)]),'viola':([('v_viola',.5),('s_violas',.5)],[('v_viola',1),('s_violas',1)]),'cello':([('v_celli',.4),('s_celli',.5)],[('v_celli',1),('s_celli',1)]),'double-bass':([('v_bass',.7),('s_basses',.4)],[('v_bass',.7),('s_basses',1)]),
'flute':([('v_flute',.8),('s_flutes',.5)],)*2,'oboe':([('v_oboe',.7),('s_oboes',.6)],)*2,'clarinet':([('v_clarinet',.8),('s_clarinets',.6)],)*2,'bassoon':([('v_bassoon',.8),('s_bassoons',.6)],)*2,
'french-horn':([('v_horn',.6),('s_hornsmp',.3),('s_hornsff',.3)],[('s_hornsmp',1),('s_hornsff',1),('v_horn',.4)]),'trumpet':([('v_trumpet',.5),('s_trumpets',.6)],[('s_trumpets',1.2),('v_trumpet',.3)]),'trombone':([('s_trombones',.6)],[('s_trombones',1.2)]),'tuba':([('v_tuba',.7),('s_tuba',.7)],[('v_tuba',.7),('s_tuba',.9)])}
C=63*2**(np.arange(0,16)/2.)
def pw(q): return 10*np.log10((10**(q/10)).sum())
def offsets(t,rs,cl=9):
    """how another player or section differs in tone, by half octaves"""
    acc=[[] for c in C]
    for r in rs:
        M=r['M'];K=len(M);m=ev(t,r['note'],r['d'],r['f'],K);ok=(M>r['Nn']+3)&(M>M.max()-55);e=(M-pw(M))-(m-pw(m));f=r['f']*np.arange(1,K+1)
        for a in range(K):
            if ok[a]:
                c=int(round(2*np.log2(f[a]/63)))
                if 0<=c<len(C): acc[c].append(e[a])
    n=np.array([len(q) for q in acc]); v=np.array([np.median(q) if len(q) else 0 for q in acc])*n/(n+6.); return np.clip(v,-cl,cl)
O=pickle.load(open(REC+'/other.pkl','rb'))
def smooth(E): 
    E=E.copy()
    for _ in range(2): E=np.convolve(np.r_[E[0],E,E[-1]],[.25,.5,.25],'valid')
    return E
def build():
    out={}
    for i in INS:
        R=[r for r in load(i) if RG[i][0]<=r['note']<=RG[i][1]]; t=fit(R,name=i)
        res=[]
        for L in SRC[i]:
            E=np.zeros(len(C)); W=1.0
            for s,w in L: E+=w*offsets(t,[prep(r) for r in O[s] if RG[i][0]-1<=r['note']<=RG[i][1]+1]); W+=w
            E=smooth(E/W); res.append(E-np.average(E[4:10]))
        t['Esolo'],t['Esec']=res; t['R']=None; out[i]=t
        print('            solo',' '.join('%+5.1f'%x for x in t['Esolo'])); print('            sect',' '.join('%+5.1f'%x for x in t['Esec']))
    pickle.dump(out,open(REC+'/final.pkl','wb')); return out
if __name__=='__main__': build()
