import time,math,random
def T(n,f):
    b=1e9
    for _ in range(3):
        t=time.perf_counter();f();b=min(b,time.perf_counter()-t)
    print("%-12s %.2f ms"%(n,b*1e3))
r=random.Random(1);d=lambda n:r.randrange(10**(n-1),10**n)
a,b=d(100000),d(100000);T("mul100k",lambda:a*b)
c,e=d(40000),d(20000);T("div200k",lambda:c//e)
m=d(617)|1;x=d(617);y=d(617);T("expmod2048",lambda:pow(x,y,m))
m2=d(154)|1;T("expmod512x10",lambda:[pow(d(154),d(154),m2) for _ in range(10)])
T("gcd40k",lambda:math.gcd(d(40000),d(40000)))
def fib():
    x,y=0,1
    for _ in range(20000): x,y=y,x+y
T("fib20k",fib)
A=[r.random() for _ in range(1000000)];B=[r.random() for _ in range(1000000)]
T("sum",lambda:sum(A));T("max",lambda:max(A));T("sort",lambda:sorted(A));T("dotzip",lambda:sum(p*q for p,q in zip(A,B)));T("hsin",lambda:[math.sin(p) for p in A]);T("rand1M",lambda:[random.random() for _ in range(1000000)])
def sieve():
    n=1000000;s=[True]*(n+1);i=2
    while i*i<=n:
        if s[i]:
            j=i*i
            while j<=n: s[j]=False;j+=i
        i+=1
T("sieve1M",sieve)
n=120;P=[[i*j%7+.5 for j in range(n)] for i in range(n)];Q=[[float(i+j) for j in range(n)] for i in range(n)]
def mm(): return [[sum(P[i][k]*Q[k][j] for k in range(n)) for j in range(n)] for i in range(n)]
T("matmul120",mm)
