import os
REC=os.environ.get('REC','/tmp/rec')   # where the recordings and the results are
import sys; 
from steady import *
KN=np.array([1,2,3,4,5,6,7,8,10,12,16,20,26,34,44,64.]); DN=np.array([.12,.55,.95])
BF=50*2**(np.arange(0,100)/12.)
def hat(x,nodes):
    x=np.clip(x,nodes[0],nodes[-1]); j=np.clip(np.searchsorted(nodes,x)-1,0,len(nodes)-2); u=(x-nodes[j])/(nodes[j+1]-nodes[j]); return j,u
def fit(R,step=5.0,lamB=.6,odd=False,smB=1.0,verbose=True,name=''):
    lo=min(r['note'] for r in R); hi=max(r['note'] for r in R); nr=max(3,int(round((hi-lo)/step))+1); RN=np.linspace(lo,hi,nr)
    nB=len(BF); nD=nr*len(DN)*len(KN); nn=len(R); n=nB+nD+nn
    rows=[];y=[];w=[]
    I=[];J=[];V=[];ro=0;lk=np.log2(KN)
    for q,r in enumerate(R):
        M=r['M']; ok=(M>r['Nn']+4)&(M>M.max()-62); k=np.arange(1,len(M)+1); f=k*r['f']
        ok&=(f<14500)
        kk=k[ok]; jb,ub=hat(np.log2(f[ok]/50)*12,np.arange(nB)*1.); jr,ur=hat(np.array([float(r['note'])]),RN); jd,ud=hat(np.array([r['d']]),DN); jk,uk=hat(np.log2(kk),lk)
        for a in range(len(kk)):
            I+= [ro,ro,ro]; J+=[jb[a],jb[a]+1,nB+nD+q]; V+=[1-ub[a],ub[a],1.]
            for x,wx in((jr[0],1-ur[0]),(jr[0]+1,ur[0])):
                for z,wz in((jd[0],1-ud[0]),(jd[0]+1,ud[0])):
                    for c,wc in((jk[a],1-uk[a]),(jk[a]+1,uk[a])):
                        p=wx*wz*wc
                        if p>0: I.append(ro);J.append(nB+(x*len(DN)+z)*len(KN)+c);V.append(p)
            y.append(M[ok][a]); w.append(1.0 if kk[a]<=20 else .5); ro+=1
    from scipy.sparse import csr_matrix
    X=csr_matrix((V,(I,J)),shape=(ro,n)); y=np.array(y);w0=np.array(w)
    reg=np.zeros((n,n))
    def pen(idx,co,l):
        for a,ca in zip(idx,co):
            for b,cb in zip(idx,co): reg[a,b]+=l*ca*cb
    for b in range(nB): pen([b],[1],lamB)
    for b in range(1,nB-1): pen([b-1,b,b+1],[1,-2,1],smB)
    D=lambda r,d,k:nB+(r*len(DN)+d)*len(KN)+k
    for d in range(len(DN)):
        for k in range(len(KN)):
            for r in range(1,nr-1): pen([D(r-1,d,k),D(r,d,k),D(r+1,d,k)],[1,-2,1],1.5)
            for r in range(nr-1): pen([D(r,d,k),D(r+1,d,k)],[1,-1],.05)
    for r in range(nr):
        for k in range(len(KN)): pen([D(r,0,k),D(r,1,k),D(r,2,k)],[1,-2,1],.8); pen([D(r,0,k),D(r,1,k)],[1,-1],.05); pen([D(r,1,k),D(r,2,k)],[1,-1],.05)
        for d in range(len(DN)):
            for k in range(7,len(KN)-1): pen([D(r,d,k-1),D(r,d,k),D(r,d,k+1)],[1,-2,1],1.0)
            for k in range(len(KN)): pen([D(r,d,k)],[1],1e-4)
    reg[np.arange(nB+nD,n),np.arange(nB+nD,n)]+=1e-4
    ww=w0.copy()
    for it in range(6):
        W=X.multiply(ww[:,None]).tocsr(); s=np.linalg.solve((X.T@W).toarray()+reg,X.T@(ww*y)); e=y-X@s; sc=1.5*np.median(np.abs(e))+1; ww=w0/np.maximum(1,np.abs(e)/(2*sc))
    B=s[:nB];Dm=s[nB:nB+nD].reshape(nr,len(DN),len(KN))
    if verbose: print('%-12s notes %d..%d nodes %d  spread left %.1f dB (median %.1f), B rms %.1f'%(name,lo,hi,nr,np.sqrt(np.average(e**2,weights=w0)),np.median(np.abs(e)),B[12:80].std()))
    return dict(B=B,D=Dm,RN=RN,err=e)
if __name__=='__main__':
    T={}
    for i in INS:
        R=load(i); T[i]=fit(R,name=i)
    pickle.dump(T,open(REC+'/tables.pkl','wb'))
