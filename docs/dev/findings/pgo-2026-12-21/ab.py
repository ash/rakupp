# ab.py REPS PLAIN PGO FILE... : A/B with alternating order; best wall, best user+sys CPU, fewest instructions
import subprocess,sys,time,re,hashlib,os,json
reps=int(sys.argv[1]); bins=sys.argv[2:4]; flags=os.environ.get('RFLAGS','').split()
rows=[]
for f in sys.argv[4:]:
    m=[dict(w=9e9,c=9e9,i=9e18,y=9e18,o=set(),rc=set()) for _ in bins]
    for r in range(reps):
        for k in ((0,1) if r%2==0 else (1,0)):
            t=time.perf_counter()
            p=subprocess.run(['/usr/bin/time','-l',bins[k],*flags,f],stdin=subprocess.DEVNULL,capture_output=True,cwd='/Users/ash/rakupp')
            w=time.perf_counter()-t; e=p.stderr.decode(errors='replace'); d=m[k]
            g=lambda pat:float(re.findall(pat,e)[-1])
            d['w']=min(d['w'],w); d['c']=min(d['c'],g(r'([\d.]+) user')+g(r'([\d.]+) sys'))
            d['i']=min(d['i'],g(r'(\d+)\s+instructions retired')); d['y']=min(d['y'],g(r'(\d+)\s+cycles elapsed'))
            d['o'].add(hashlib.md5(p.stdout).hexdigest()); d['rc'].add(p.returncode)
    a,b=m; pc=lambda k:(b[k]/a[k]-1)*100
    same='same' if a['o']==b['o'] and a['rc']==b['rc'] else 'DIFFERENT'
    if a['rc']!={0}: same+=f" rc={a['rc']}"
    n=os.path.basename(f)[:-5]; rows.append(dict(name=n,wall=b['w']/a['w'],ins=b['i']/a['i'],cyc=b['y']/a['y'],w0=a['w'],w1=b['w']))
    print(f"{n:16} wall {a['w']*1e3:8.1f} -> {b['w']*1e3:8.1f} ms {pc('w'):+6.1f}%  instr {pc('i'):+6.1f}%  cycles {pc('y'):+6.1f}%  {same}",flush=True)
from math import log,exp
gm=lambda k:(exp(sum(log(r[k]) for r in rows)/len(rows))-1)*100
print(f"GEOMEAN of {len(rows)}: wall {gm('wall'):+.1f}%  instr {gm('ins'):+.1f}%  cycles {gm('cyc'):+.1f}%")
json.dump(rows,open(os.environ.get('OUT','/dev/null'),'w'))
