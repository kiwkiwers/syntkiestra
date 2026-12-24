import os
REC=os.environ.get('REC','/tmp/rec')   # where the recordings and the results are
# What a technique changes, against the same instrument playing normally: by harmonic number, by frequency, and its noise
import sys
import an, glob, re, pickle, numpy as np
from multiprocessing import Pool
T={'violin':['con-sord','arco-sul-ponticello','arco-sul-tasto','arco-tremolo','arco-col-legno-tratto','natural-harmonic','artificial-harmonic','non-vibrato','molto-vibrato','arco-au-talon',"arco-punta-d'arco"],
'viola':['natural-harmonic','artificial-harmonic','arco-tremolo','arco-au-talon','molto-vibrato','non-vibrato','con-sord','arco-sul-ponticello','arco-sul-tasto'],'cello':['arco-harmonic','arco-tremolo','con-sord','arco-sul-tasto','arco-sul-ponticello','arco-au-talon','molto-vibrato','non-vibrato'],'double-bass':['natural-harmonic','arco-tremolo','con-sord','arco-sul-ponticello','arco-sul-tasto','arco-au-talon'],
'flute':['fluttertonguing'],'clarinet':['fluttertonguing'],'bassoon':['fluttertonguing'],'english-horn':['fluttertonguing'],'trumpet':['fluttertonguing'],'trombone':['fluttertonguing','vibrato'],'french-horn':['mute'],'tuba':['mute','vibrato']}
def main():
    F=[]
    for i,ts in T.items():
        for t in ts: F+=sorted(glob.glob(f'{REC}/wavt/{i}_*_{t}.wav'))
    print(len(F))
    with Pool(2) as P: R=P.map(an.one,F,chunksize=4)
    bad=[r for r in R if not isinstance(r,dict)]; R=[r for r in R if isinstance(r,dict)]; print(len(R),'bad',len(bad),bad[:2]); pickle.dump(R,open(REC+'/tech.pkl','wb'))
if __name__=='__main__': main()
