import os
REC=os.environ.get('REC','/tmp/rec')   # where the recordings and the results are
# the second set of players (OrchideaSOL), fitted like the first: height x loudness x harmonic, and the body
import sys; from fitD import *; import pickle,re
S=pickle.load(open(REC+'/sol.pkl','rb')); NM={'Violin':'violin','Viola':'viola','Violoncello':'cello','Contrabass':'double-bass','Flute':'flute','Oboe':'oboe','Clarinet_Bb':'clarinet','Bassoon':'bassoon','Horn':'french-horn','Trumpet_C':'trumpet','Trombone':'trombone','Bass_Tuba':'tuba'}
RGN={'violin':(55,100),'viola':(48,91),'cello':(36,81),'double-bass':(28,64),'flute':(60,98),'oboe':(58,91),'clarinet':(50,93),'bassoon':(34,74),'french-horn':(34,77),'trumpet':(52,86),'trombone':(40,77),'tuba':(26,62)}
if __name__=='__main__':
    T={}
    for a,i in NM.items():
        R=[]
        for r in S:
            if r['ins']!=a or r['tech'] not in('ordinario','ordinario_high_register') or abs(r['cents'])>45: continue
            R.append(dict(note=r['note'],f=float(r['f0']),d={'pp':.25,'p':.35,'mf':.6,'f':.8,'ff':.93}[r['dyn']],M=r['M'],Nn=r['N'],string=r['string']))
        T[i]=fit(R,name=i); T[i]['R']=None
    pickle.dump(T,open(REC+'/tablesB.pkl','wb'))
    A=pickle.load(open(REC+'/final.pkl','rb')); 
    for i in T: print(i,'body A against B: correlation %.2f'%np.corrcoef(A[i]['B'][12:84],T[i]['B'][12:84])[0,1])
