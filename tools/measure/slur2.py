import os
REC=os.environ.get('REC','/tmp/rec')   # where the recordings and the results are
import pickle,numpy as np
R=pickle.load(open(REC+'/slurs.pkl','rb')); 
def cross(T,E,th,rising):
    i=np.where((E[1:]>=th)&(E[:-1]<th) if rising else (E[1:]<th)&(E[:-1]>=th))[0]
    if not len(i): return np.nan
    j=i[np.argmin(np.abs(T[i]))]; return (T[j]+(th-E[j])/(E[j+1]-E[j])*.004)*1000
print('%-12s %-13s %-8s %3s | glide | old off(50%%) new on(50%%) | dip dB at ms width | highs dip'%('','','',''))
for ins in 'violin viola cello double-bass flute oboe clarinet bassoon french-horn trumpet trombone tuba'.split():
    for tech in ('legato','tongued-slur','nonlegato','detache','tenuto'):
        for nm,lo,hi in (('1-2',.7,2.5),('3-5',2.5,5.5),('6-12',5.5,13)):
            for sg in (1,-1):
                Q=[r for r in R if r['ins']==ins and r['tech'].replace('arco-','')==tech and lo<=abs(r['d'])<hi and np.sign(r['d'])==sg]
                if len(Q)<5: continue
                off=[cross(r['T'],r['E1'],.5,False) for r in Q]; on=[cross(r['T'],r['E2'],.5,True) for r in Q]; T=Q[0]['T']; z=np.abs(T)<=.09
                Lm=np.median([r['L'] for r in Q],0); H=np.median([r['LH'] for r in Q],0); dip=np.median([r['L'][z].min() for r in Q]); at=np.median([T[z][np.argmin(r['L'][z])] for r in Q])*1000; wid=np.median([(r['L'][np.abs(T)<.12]<r['L'][z].min()/2).sum()*4 for r in Q]); hd=np.median([r['LH'][z].min() for r in Q])
                print('%-12s %-13s %-5s%s n%3d | %4.0f | %4.0f %4.0f | %5.1f %4.0f %4.0f | %5.1f'%(ins,tech,nm,'up' if sg>0 else 'dn',len(Q),np.median([r['glide'] for r in Q]),np.nanmedian(off),np.nanmedian(on),dip,at,wid,hd))
