import os
REC=os.environ.get('REC','/tmp/rec')   # where the recordings and the results are
import sys; 
from fitD import *
F=pickle.load(open(REC+'/final.pkl','rb'))
def regdev(i,nP=5):
    """what changes with the register beyond what a body and a fixed bow or reed explain"""
    t=F[i]; RN=t['RN']; P=np.linspace(RN[0],RN[-1],nP); kk=KN.astype(int); D=np.array([[np.interp(p,RN,t['D'][:,1,c]) for c in range(len(KN))] for p in P])
    f=np.array([[440*2**((p-69)/12)*k for k in kk] for p in P]); nb=28; nk=len(kk); n=nb+nk+nP; A=np.zeros((n,n));b=np.zeros(n)
    W=np.where(f<9000,1,.05)*np.where(D>D.max(1,keepdims=True)-55,1,.1)
    for p in range(nP):
        for c in range(nk):
            x=np.clip(np.log2(f[p,c]/40)*3,0,nb-1.001); j=int(x);u=x-j; idx=[j,j+1,nb+c,nb+nk+p]; v=[1-u,u,1,1]
            for a,va in zip(idx,v):
                b[a]+=W[p,c]*va*D[p,c]
                for q,vq in zip(idx,v): A[a,q]+=W[p,c]*va*vq
    for j in range(1,nb-1):
        for a,va in zip((j-1,j,j+1),(1,-2,1)):
            for q,vq in zip((j-1,j,j+1),(1,-2,1)): A[a,q]+=.5*va*vq
    for c in range(1,nk-1):
        for a,va in zip((c-1,c,c+1),(1,-2,1)):
            for q,vq in zip((c-1,c,c+1),(1,-2,1)): A[nb+a,nb+q]+=.02*va*vq
    A+=np.eye(n)*1e-3; s=np.linalg.solve(A,b); E=np.zeros_like(D)
    for p in range(nP):
        for c in range(nk):
            x=np.clip(np.log2(f[p,c]/40)*3,0,nb-1.001); j=int(x);u=x-j; E[p,c]=D[p,c]-(s[j]*(1-u)+s[j+1]*u+s[nb+c]+s[nb+nk+p])
    return E
if __name__=='__main__':
    print(' '*16,' '.join('%5d'%k for k in KN))
    for i in INS:
        E=regdev(i)
        for p in range(5): print('%-12s %d  '%(i if p==0 else '',p),' '.join('%+5.1f'%x for x in E[p]))
