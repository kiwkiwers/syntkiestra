import os
REC=os.environ.get('REC','/tmp/rec')   # where the recordings and the results are
import pickle,numpy as np,sys; 
R=pickle.load(open(REC+'/slurs.pkl','rb')); T=R[0]['T']; I=[np.argmin(abs(T-u/1000)) for u in range(-100,161,20)]
print(' '*34,' '.join('%5d'%(1000*T[i]) for i in I))
LEG={'violin':['arco-legato'],'viola':['arco-legato'],'cello':['arco-legato'],'double-bass':['arco-legato'],'flute':['legato'],'oboe':['tongued-slur'],'clarinet':['tongued-slur'],'bassoon':['legato'],'french-horn':['legato'],'trumpet':['tenuto','tongued-slur'],'trombone':['legato'],'tuba':['tongued-slur','legato','tenuto']}
for ins,t in LEG.items():
    for nm,lo,hi in (('small',.7,2.5),('big',2.5,13)):
        for sg in (1,-1):
            Q=[r for r in R if r['ins']==ins and r['tech'] in t and lo<=abs(r['d'])<hi and np.sign(r['d'])==sg]
            if len(Q)<4: continue
            L=np.array([r['L'] for r in Q]);H=np.array([r['LH'] for r in Q])
            print('%-12s %-6s %s n%3d  all  '%(ins,nm,'up' if sg>0 else 'dn',len(Q)),' '.join('%5.1f'%np.median(L[:,i]) for i in I)); print(' '*26,' highs ',' '.join('%5.1f'%np.median(H[:,i]) for i in I))
