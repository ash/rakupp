# ab-linux.py REPS PLAIN PGO FILE... : ab.py for Linux: best wall and best user+sys CPU, order alternating
import subprocess,sys,time,hashlib,os,resource
from math import log,exp
reps=int(sys.argv[1]); bins=sys.argv[2:4]; rows=[]
for f in sys.argv[4:]:
    m=[[9e9,9e9,set()] for _ in bins]
    for r in range(reps):
        for k in ((0,1) if r%2==0 else (1,0)):
            u0=resource.getrusage(resource.RUSAGE_CHILDREN); t=time.perf_counter()
            p=subprocess.run([bins[k],f],stdin=subprocess.DEVNULL,stdout=subprocess.PIPE,stderr=subprocess.DEVNULL)
            w=time.perf_counter()-t; u1=resource.getrusage(resource.RUSAGE_CHILDREN)
            m[k][0]=min(m[k][0],w); m[k][1]=min(m[k][1],u1.ru_utime+u1.ru_stime-u0.ru_utime-u0.ru_stime)
            m[k][2].add((p.returncode,hashlib.md5(p.stdout).hexdigest()))
    a,b=m; rows.append((b[0]/a[0],b[1]/a[1]))
    print(f"{os.path.basename(f)[:-5]:16} wall {a[0]*1e3:8.1f} -> {b[0]*1e3:8.1f} ms {(b[0]/a[0]-1)*100:+6.1f}%  cpu {(b[1]/a[1]-1)*100:+6.1f}%  {'same' if a[2]==b[2] else 'DIFFERENT'}",flush=True)
g=lambda j:(exp(sum(log(r[j]) for r in rows)/len(rows))-1)*100
print(f"GEOMEAN of {len(rows)}: wall {g(0):+.1f}%  cpu {g(1):+.1f}%")
