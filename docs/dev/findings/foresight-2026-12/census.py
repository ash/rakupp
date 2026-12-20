# How far the "know the answer" ideas of FORESIGHT-PLAN.md could reach, counted
# from parse trees (`rakupp --ast`). No program is run.
#
#   python3 -I census.py RAKUPP EMPTY-DIR CLOSED-LIST ROOT...
#
# CLOSED-LIST gets the paths of the programs that take no input, for cputime.py.
# The rules are syntactic and rough: a sub is "pure" when its body uses only its
# own variables, operators and the functions and methods listed here.
import subprocess, sys, os, re, collections, json
from concurrent.futures import ThreadPoolExecutor
BIN,EMPTY,OUT=map(os.path.abspath,sys.argv[1:4]); ROOTS=[os.path.abspath(x) for x in sys.argv[4:]]; HOME=os.path.expanduser('~')
EXT=('.raku','.pl','.p6','.pl6','.rakumod','.pm6')
def files():
    for root in ROOTS:
        for d,ds,fs in os.walk(root):
            ds[:]=[x for x in ds if x not in('.git','rejected','harness','expected')]
            for f in fs:
                if f.endswith(EXT): yield os.path.join(d,f)
def dump(f):
    try:
        p=subprocess.run([BIN,'--ast',f],stdin=subprocess.DEVNULL,capture_output=True,timeout=10,cwd=EMPTY)
        o=p.stdout.decode('utf8','replace')
        return f,(o if p.returncode==0 and o.startswith('Program') else None)
    except subprocess.TimeoutExpired: return f,None
class N:
    __slots__=('k','d','c','lab')
    def __init__(s,k,d,lab=''): s.k=k;s.d=d;s.c=[];s.lab=lab
def parse(t):
    root=N('Program','');st=[(0,root)]
    for l in t.split('\n')[1:]:
        if not l.strip(): continue
        ind=len(l)-len(l.lstrip(' ')); a,_,b=l.partition('│'); n=N(a.strip(),b.strip())
        while st[-1][0]>=ind: st.pop()
        st[-1][1].c.append(n); st.append((ind,n))
    return root
def walk(n):
    yield n
    for c in n.c: yield from walk(c)
INPUT=set('get prompt lines slurp open dir getc words run shell qx EVAL EVALFILE time now rand roll pick start sleep react await connect listen unlink mkdir spurt rename copy require tap'.split())
PUREB=set('abs sqrt sin cos tan exp log log10 floor ceiling round truncate min max uc lc chars ord chr elems sum reverse join sprintf not so defined substr index rindex flip gcd lcm is-prime Int Num Str Rat return'.split())
PMETH=set('.abs .sqrt .floor .ceiling .round .truncate .uc .lc .tc .chars .ord .chr .elems .sum .reverse .join .fmt .substr .index .flip .is-prime .Int .Num .Str .Rat .Bool .comb .words .split .min .max .sign .base .polymod .numerator .denominator .head .tail .sort .unique .first .contains .starts-with .ends-with'.split())
OKK={'Binary','Unary','Ternary','If','Unless','VarExpr','IntLit','NumLit','RatLit','StrLit','InterpStr','Return','Block','cond:','then:','else:','param','Range','list:','invocant:','BoolLit','While','Chain','ExprStmt'}
def impure(root):
    r=set()
    for n in walk(root):
        w=n.d.split()[0] if n.d else ''
        if n.k in('Call','NameTerm') and w in INPUT: r.add('call:'+w)
        elif n.k=='MethodCall' and w.lstrip('.') in INPUT-{'words','lines','copy','time','tap'}: r.add('meth:'+w)
        elif n.k=='MethodCall' and w in('.IO','.lines') : r.add('meth:'+w)
        elif n.k=='VarExpr' and re.match(r'[$@%&]\*',w) : r.add('dyn:'+w)
        elif n.k=='Sub' and w=='MAIN': r.add('MAIN')
        elif n.k in('Use','UseStmt','Import') and not re.match(r'(v6|strict|lib|MONKEY|experimental)',n.d): r.add('use')
        elif re.search(r'React|Supply|Whenever|Start|Await',n.k): r.add('async')
    return r
def main():
    fs=sorted(set(files())); C=collections.Counter(); kinds=collections.Counter(); why=collections.Counter(); ex=collections.defaultdict(list); closed=[]
    with ThreadPoolExecutor(4) as ex_: res=list(ex_.map(dump,fs))
    for f,t in res:
        C['files']+=1
        if t is None: C['unparsed']+=1; continue
        root=parse(t); ns=list(walk(root)); C['nodes']+=len(ns)
        for n in ns: kinds[n.k]+=1
        im=impure(root)
        if not im:
            C['closed program']+=1; closed.append(f)
        for w in {x.split(':')[0]+':'+x.split(':')[-1] if ':' in x else x for x in im}: why[w]+=1
        loops=[n for n in ns if n.k in('For','While','Until','Loop','CLoop','Repeat')]
        for n in loops:
            C['loop']+=1
            if n.k!='For': C['loop while/loop']+=1; continue
            li=next((c for c in n.c if c.k=='list:'),None); body=[c for c in n.c if c.k!='list:']
            rng=li and li.c and li.c[0].k=='Range' or (li and li.c and li.c[0].k=='Unary' and li.c[0].d.startswith('^'))
            if rng: C['for over a Range']+=1
            def red(s):
                if s.k=='Block': return s.c and all(map(red,s.c))
                if s.k=='Unary' and s.d.split()[0] in('++','--'): return s.c[0].k=='VarExpr' and s.c[0].d.startswith('$')
                return s.k=='Assign' and s.d.split()[0] in('+=','-=') and s.c[0].k=='VarExpr' and all(m.k in('VarExpr','IntLit') and not m.d.startswith(('@','%')) or (m.k=='Binary' and m.d.split()[0] in('+','-','*')) for c in s.c for m in walk(c))
            if rng and body and all(map(red,body)): C['closed-form loop']+=1; ex['closed'].append(f)
        blocks=[n for n in ns if n.k=='MethodCall' and n.d.split()[0] in('.map','.grep','.sort','.first','.classify','.reduce','.flatmap')]
        C['list-method call site']+=len(blocks)
        subs={}
        for n in ns:
            if n.k in('Sub','MultiSub') and n.d:
                k=n.d.split()[0].split('(')[0]
                if k in subs: subs[k].c+=n.c
                else: m=N('Sub',n.d); m.c=list(n.c); subs[k]=m
        pure=dict.fromkeys(subs,True)
        def ok(name,n):
            own={p.d.split(':')[0].split()[0].lstrip('*:+|') for p in walk(n) if p.k=='param' and p.d}|{v.d.split()[0] for v in walk(n) if v.k=='VarExpr' and '[decl my]' in v.d}|{'$_'}
            for p in n.c:
                for m in walk(p):
                    w=m.d.split()[0] if m.d else ''
                    if m.k=='VarExpr':
                        if w not in own: return False
                    elif m.k=='Assign':
                        if m.c[0].k!='VarExpr' or not m.c[0].d.startswith('$'): return False
                        if '[decl my]' not in m.c[0].d and m.c[0].d.split()[0] not in own: return False
                    elif m.k in('Call','NameTerm'):
                        if w in subs:
                            if not pure[w]: return False
                        elif w not in PUREB: return False
                    elif m.k=='MethodCall':
                        if w not in PMETH: return False
                    elif m.k=='For': pass
                    elif m.k not in OKK: return False
            return True
        ch=True
        while ch:
            ch=False
            for k,n in subs.items():
                if pure[k] and not ok(k,n): pure[k]=False; ch=True
        for k,n in subs.items():
            C['named sub']+=1
            if pure[k]:
                C['pure sub']+=1
                self_=sum(1 for m in walk(n) if m.k=='Call' and m.d.split()[0]==k)
                if self_: C['pure, recursive']+=1
                if self_>=2: C['pure, calls itself at 2+ sites']+=1; ex['tree'].append(f+' '+k)
    for k,v in C.most_common(): print(f'{v:8} {k}')
    print('-- why not closed (programs)'); [print(f'{v:6} {k}') for k,v in why.most_common(22)]
    open(OUT,'w').write('\n'.join(closed))
    for k,v in ex.items(): print('--',k,len(v)); [print('  ',x.replace(HOME,'~')) for x in v[:40]]
main()
