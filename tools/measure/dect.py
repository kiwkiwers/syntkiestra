import os
REC=os.environ.get('REC','/tmp/rec')   # where the recordings and the results are
import os,glob,subprocess
from multiprocessing import Pool
def one(a):
    s,d=a
    if not os.path.exists(d): subprocess.run(['ffmpeg','-v','error','-y','-i',s,'-ac','1','-ar','44100','-c:a','pcm_s16le',d])
os.makedirs(REC+'/wavt',exist_ok=True); J=[]
for p in glob.glob(REC+'/philharmonia/data/*/*/*.mp3'):
    b=os.path.basename(p)[:-4]; q=b.split('_')
    if len(q)<5 or not q[4]: continue
    if not os.path.exists(REC+'/wav/'+b+'.wav'): J.append((p,REC+'/wavt/'+b+'.wav'))
    elif q[4] not in('normal','arco-normal') and not os.path.exists(REC+'/wavt/'+b+'.wav'): os.symlink(REC+'/wav/'+b+'.wav',REC+'/wavt/'+b+'.wav')
print(len(J))
with Pool(2) as P: P.map(one,J,chunksize=20)
