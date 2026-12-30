# every instrument alone and dry: A steady notes without vibrato or ornaments, 3 loudnesses + a second take; B as it plays by itself
import sys,os,pickle; sys.path[:0]=['/tmp/rec']; import newins; from newins import *; newins.R='/tmp/r32'
from multiprocessing import Pool
RE=list(map(int,open('/tmp/reach.txt').read().split('\n')[0].split(',')))
GRID=[31,36,41,46,51,56,61,66,71,76,81,86,91]; SR=48000; D,G=2.2,1.0
def job(i):
    n=NM[i]; lo,hi=RE[2*(i-1)],RE[2*(i-1)+1]; notes=[g for g in GRID if lo<=g<=hi]; out={}
    for tag,cc,vel,x in (('p',22,45,'vib=0'),('m',64,80,'vib=0'),('f',112,112,'vib=0'),('m2',64,80,'vib=0'),('own',64,80,'idiom=0.6,vib=0.5')):
        ns=notes if tag!='m2' else notes[::-1]
        y=one(n,ns,0,cc=cc,vel=vel,dur=D,gap=G,x=x).mean(1).astype(np.float32); out[tag]={k:y[int((.3+j*(D+G)-.05)*SR):int((.3+j*(D+G)+D+.6)*SR)].copy() for j,k in enumerate(ns)}
    pickle.dump(out,open(f'/tmp/red/{i}.pkl','wb')); return n
if __name__=='__main__':
    ids=[i for i in range(2,len(NM)) if NM[i] and not NM[i].startswith('Own') and NM[i]!='Nobody']; ids=[i for i in ids if not os.path.exists(f'/tmp/red/{i}.pkl')]
    print(len(ids),NM[2],NM[-2:]); 
    with Pool(2) as p:
        for k,n in enumerate(p.imap(job,ids)): 
            if k%20==0: print(k,n,flush=True)
    print('done')
