import zipfile,os
ZIP=os.environ.get('SOL','OrchideaSOL2020.zip')   # the release as it is downloaded, or a zip with that zip in it
class Sub:   # a window on a stored member
    def __init__(s,f,a,n): s.f=f;s.a=a;s.n=n;s.p=0
    def seek(s,o,w=0): s.p=o if w==0 else s.p+o if w==1 else s.n+o; return s.p
    def tell(s): return s.p
    def seekable(s): return True
    def read(s,k=-1):
        if k is None or k<0: k=s.n-s.p
        k=min(k,s.n-s.p); s.f.seek(s.a+s.p); b=s.f.read(k); s.p+=len(b); return b
def inner():
    f=open(ZIP,'rb'); z=zipfile.ZipFile(f); i=max(z.infolist(),key=lambda q:q.file_size)
    if not i.filename.endswith('.zip'): return z
    assert i.compress_type==0,i.compress_type
    f.seek(i.header_offset); h=f.read(30); a=i.header_offset+30+int.from_bytes(h[26:28],'little')+int.from_bytes(h[28:30],'little')
    return zipfile.ZipFile(Sub(open(ZIP,'rb'),a,i.file_size))
