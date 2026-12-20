# CPU time of each program in a list, one at a time, stopped after 3 seconds.
# It RUNS them: give it census.py's CLOSED-LIST, and an empty directory to run in.
#
#   python3 -I cputime.py RAKUPP LIST EMPTY-DIR
import os,sys,subprocess,threading,signal
B=os.path.abspath(sys.argv[1]); r=[]; to=[]
for f in open(sys.argv[2]).read().split('\n'):
    p=subprocess.Popen([B,f],stdin=subprocess.DEVNULL,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL,cwd=sys.argv[3],start_new_session=True)
    hit=[]
    def kill(p=p):
        hit.append(1)
        try: os.killpg(p.pid,signal.SIGKILL)
        except OSError: pass
    t=threading.Timer(3,kill); t.start(); _,st,u=os.wait4(p.pid,0); t.cancel(); p.returncode=st
    ms=(u.ru_utime+u.ru_stime)*1000
    (to if hit else r).append((ms,f))
r.sort(); n=len(r); print('finished',n,'stopped at 3 s',len(to))
print('CPU ms: median %.1f  p90 %.1f  p99 %.1f  max %.0f  total %.0f'%(r[n//2][0],r[n*9//10][0],r[n*99//100][0],r[-1][0],sum(x for x,_ in r)))
for lim in (10,20,50,100,500,1000): print('over',lim,'ms:',sum(x>lim for x,_ in r))
for x,f in r[::-1][:22]: print('%8.0f %s'%(x,f.replace(os.path.expanduser('~/'),'~/')))
for x,f in to: print(' stopped',f.replace(os.path.expanduser('~/'),'~/'))
