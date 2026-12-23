import os
REC=os.environ.get('REC','/tmp/rec')   # where the recordings and the results are
import sys; 
from steady import *
G=[(0,1),(1,2),(2,4),(4,7),(7,12),(12,20)]
TT=np.array([0,8,16,24,32,48,64,96,128,180,260,360])/1000
import os
for i in (sys.argv[1:] or INS):
    R=[r for r in load(i) if r['L']>.55]
    lo,hi=np.percentile([r['note'] for r in R],[5,95])
    for reg in ((0,.5),(.5,1)):
      for dn,(a,b) in {'soft':(0,.35),'mid':(.35,.7),'loud':(.7,1)}.items():
        Q=[r for r in R if a<=r['d']<b and reg[0]<=(r['note']-lo)/(hi-lo+.01)<reg[1]]
        if len(Q)<8: continue
        print('%-11s %s %-4s n%d per %.0f ms'%(i,'low ' if reg[0]==0 else 'high',dn,len(Q),np.median([1000*4/r['f'] for r in Q])))
        tab=[]
        for g in G:
            c=[]
            for r in Q:
                A=r['A']; 
                if A.shape[1]<g[1]: continue
                e=np.sqrt((10**(A[:,g[0]:g[1]]/10)).sum(1)); q=np.median(e[r['s']]); 
                if 20*np.log10(q)< r['M'].max()-45: continue
                tot=10**(r['tot']/20); qt=np.median(tot[r['s']]); on=r['t'][np.argmax(tot>.1*qt)]
                c.append(np.interp(TT+on-.0,r['t'],e/q))
            if len(c)>5: tab.append((g,np.median(c,0)))
        for g,c in tab: print('   h%2d-%2d '%(g[0]+1,g[1]),' '.join('%4.2f'%x for x in c))
