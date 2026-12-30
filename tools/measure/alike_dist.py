import pickle,numpy as np,sys; sys.path[:0]=['/tmp/rec']; from newins import NM
A=pickle.load(open('/tmp/red/A.pickle','rb')); ids=sorted(A)
def dl(x,y,fl=-45): 
    x=np.maximum(x,fl);y=np.maximum(y,fl); w=(np.maximum(x,y)-fl)/-fl+1e-3; return np.sqrt((w*(x-y)**2).sum()/w.sum())
def D(a,b,sa=('p','m','f'),sb=None):
    o={'early':[],'mid':[],'env':[],'noise':[]}
    for ta,tb in zip(sa,sb or sa):
        for k in set(A[a][ta])&set(A[b][tb]):
            x,y=A[a][ta][k],A[b][tb][k]; o['early'].append(dl(x['early'],y['early'])); o['mid'].append(dl(x['mid'],y['mid'])); o['env'].append(np.sqrt(np.mean((np.maximum(x['env'],-40)-np.maximum(y['env'],-40))**2))); o['noise'].append(np.sqrt(np.mean((np.maximum(x['noise'],-65)-np.maximum(y['noise'],-65))**2)))
    return [np.mean(o[c]) if o[c] else np.nan for c in ('early','mid','env','noise')]+[len(set(A[a]['m'])&set(A[b]['m']))]
if __name__=='__main__':
    S=np.array([D(i,i,('m',),('m2',)) for i in ids]); print('same instrument, second take: median',np.round(np.nanmedian(S[:,:4],0),1),'90%',np.round(np.nanpercentile(S[:,:4],90,axis=0),1))
    P=[]
    for x,i in enumerate(ids):
        for j in ids[x+1:]:
            d=D(i,j)
            if d[4]>=2: P.append((.35*d[0]+.35*d[1]+.2*d[2]+.1*d[3],i,j,d))
    P.sort(key=lambda t:t[0]); a=np.array([p[0] for p in P]); print(len(P),'pairs; median',round(np.median(a),1),'5%',round(np.percentile(a,5),1)); pickle.dump(P,open('/tmp/red/P.pickle','wb'))
    hb=lambda i:'-' if A[i]['hab'] is None or not np.isfinite(A[i]['hab']).all() else '%.1fHz %dc start %d orn %.2f'%tuple(A[i]['hab'])
    for p in P[:70]: print('%.1f'%p[0],NM[p[1]],'|',NM[p[2]],'| tone %.1f/%.1f env %.1f noise %.1f, %d notes |'%tuple(p[3]),hb(p[1]),'|',hb(p[2]))
