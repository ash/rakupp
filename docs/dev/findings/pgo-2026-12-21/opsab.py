# opsab.py REPS PLAIN PGO [NAME...]: each ops.spec probe at N and 2N, both builds, order alternating;
# per-op = cost(2N)-cost(N), from the fewest cycles / instructions
import subprocess,sys,re,os,hashlib,json,tempfile
from math import log,exp
reps=int(sys.argv[1]); bins=sys.argv[2:4]; want=set(sys.argv[4:])
R='/Users/ash/rakupp/'; tmp=tempfile.mkdtemp(dir=os.path.dirname(os.path.abspath(sys.argv[0]))); rows=[]; bad=[]
for l in open(R+'docs/dev/findings/perf-review-2026-12/ops.spec'):
    if l.startswith('#') or '@@' not in l: continue
    name,n,setup,body=l.rstrip('\n').split('@@',3); name=name.strip(); n=int(n)
    if want and name not in want: continue
    m={}; outs={}
    for k in (1,2):
        open(f'{tmp}/p{k}.raku','w').write(f"{setup}\nmy $s = 0;\nfor ^{n*k} -> $i {{ {body} }}\nsay $s;")
    for r in range(reps):
        for b in ((0,1) if r%2==0 else (1,0)):
            for k in (1,2):
                p=subprocess.run(['/usr/bin/time','-l',bins[b],f'{tmp}/p{k}.raku'],stdin=subprocess.DEVNULL,capture_output=True,cwd=tmp)
                e=p.stderr.decode(errors='replace')
                c=int(re.findall(r'(\d+)\s+cycles elapsed',e)[-1]); i=int(re.findall(r'(\d+)\s+instructions retired',e)[-1])
                q=m.setdefault((b,k),[9e18,9e18]); q[0]=min(q[0],c); q[1]=min(q[1],i)
                outs.setdefault((b,k),set()).add((p.returncode,p.stdout))
    if any(outs[0,k]!=outs[1,k] for k in(1,2)): bad.append(name)
    d=[[m[b,2][j]-m[b,1][j] for j in(0,1)] for b in(0,1)]
    if min(d[0]+d[1])<=0: print('unmeasurable',name); continue
    rows.append((d[1][0]/d[0][0],d[1][1]/d[0][1],name,d[0][0]/n,d[1][0]/n))
rows.sort()
for r in rows: print(f"{r[2]:24} cycles/op {r[3]:10.0f} -> {r[4]:10.0f}  {(r[0]-1)*100:+6.1f}%  instr {(r[1]-1)*100:+6.1f}%")
g=lambda j:(exp(sum(log(r[j]) for r in rows)/len(rows))-1)*100
print(f"GEOMEAN of {len(rows)}: cycles {g(0):+.1f}% instr {g(1):+.1f}%  slower by >2%: {sum(r[0]>1.02 for r in rows)}  >5%: {sum(r[0]>1.05 for r in rows)}; faster by >2%: {sum(r[0]<.98 for r in rows)}")
print('output differs:',bad)
