#include <gmp.h>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <vector>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <time.h>
#pragma clang fp contract(off)
typedef uint64_t W; typedef unsigned __int128 D; typedef std::vector<W> V;
static double now(){timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return t.tv_sec*1e3+t.tv_nsec/1e6;}
template<class F>double best(F f){double b=1e18;for(int i=0;i<5;i++){double t=now();f();b=std::min(b,now()-t);}return b;}
static W ninv(W n){W x=n;for(int i=0;i<6;i++)x*=2-n*x;return 0-x;}
// CIOS Montgomery product, plain portable C++
static void mm(W*r,const W*a,const W*b,const W*n,W ni,size_t k,W*t){
  memset(t,0,(k+2)*8);
  for(size_t i=0;i<k;i++){W c=0;for(size_t j=0;j<k;j++){D x=(D)a[j]*b[i]+t[j]+c;t[j]=(W)x;c=x>>64;}
    D s=(D)t[k]+c;t[k]=(W)s;t[k+1]=s>>64;
    W m=t[0]*ni;D x=(D)m*n[0]+t[0];c=x>>64;for(size_t j=1;j<k;j++){x=(D)m*n[j]+t[j]+c;t[j-1]=(W)x;c=x>>64;}
    s=(D)t[k]+c;t[k-1]=(W)s;t[k]=t[k+1]+(W)(s>>64);}
  bool ge=t[k]!=0;if(!ge){ge=true;for(size_t j=k;j-->0;)if(t[j]!=n[j]){ge=t[j]>n[j];break;}}
  if(ge){W br=0;for(size_t j=0;j<k;j++){D x=(D)t[j]-n[j]-br;r[j]=(W)x;br=(x>>64)&1;}}else memcpy(r,t,k*8);}
static void powm(V&out,V a,const V&e,const V&n){size_t k=n.size();a.resize(k);W ni=ninv(n[0]);V t(k+2),R2(k),one(k),x(k);
  mpz_t N,r;mpz_inits(N,r,NULL);mpz_import(N,k,-1,8,0,0,n.data());mpz_ui_pow_ui(r,2,128*k);mpz_mod(r,r,N);mpz_export(R2.data(),0,-1,8,0,0,r);mpz_clears(N,r,NULL);
  one[0]=1;V tb[16];for(auto&q:tb)q.resize(k);mm(tb[0].data(),one.data(),R2.data(),n.data(),ni,k,t.data());mm(tb[1].data(),a.data(),R2.data(),n.data(),ni,k,t.data());
  for(int i=2;i<16;i++)mm(tb[i].data(),tb[i-1].data(),tb[1].data(),n.data(),ni,k,t.data());
  x=tb[0];for(size_t i=e.size()*16;i-->0;){for(int s=0;s<4;s++)mm(x.data(),x.data(),x.data(),n.data(),ni,k,t.data());int d=(e[i/16]>>(4*(i%16)))&15;if(d)mm(x.data(),x.data(),tb[d].data(),n.data(),ni,k,t.data());}
  mm(x.data(),x.data(),one.data(),n.data(),ni,k,t.data());out=x;}
static V imp(mpz_t z){V v((mpz_sizeinbase(z,2)+63)/64);mpz_export(v.data(),0,-1,8,0,0,z);return v;}
// 64-bit
static inline W redc(D x,W n,W ni){W m=(W)x*ni;D y=x+(D)m*n; W t=y>>64; return t>=n?t-n:t;} // n<2^63
static W pow64(W b,W e,W n){W ni=ninv(n);W r1=(W)(((D)1<<64)%n),r2=(W)((D)r1*r1%n);W x=r1,y=redc((D)(b%n)*r2,n,ni);for(;e;e>>=1){if(e&1)x=redc((D)x*y,n,ni);y=redc((D)y*y,n,ni);}return redc(x,n,ni);}
__attribute__((noinline)) static bool isp(W n){asm volatile("":"+r"(n));if(n<2)return 0;static const W sm[]={2,3,5,7,11,13,17,19,23,29,31,37};for(W p:sm){if(n==p)return 1;if(n%p==0)return 0;}if(n<41*41)return 1;
  W d=n-1;int s=__builtin_ctzll(d);d>>=s;W ni=ninv(n),r1=(W)(((D)1<<64)%n),r2=(W)((D)r1*r1%n),m1=n-r1;
  static const W a3[]={2,7,61},a12[]={2,325,9375,28178,450775,9780504,1795265022};const W*w=n<4759123141ull?a3:a12;int c=n<4759123141ull?3:7;
  for(int i=0;i<c;i++){W a=w[i]%n;if(!a)continue;W y=redc((D)a*r2,n,ni),x=r1;for(W e=d;e;e>>=1){if(e&1)x=redc((D)x*y,n,ni);y=redc((D)y*y,n,ni);}
    if(x==r1||x==m1)continue;bool ok=0;for(int r=1;r<s;r++){x=redc((D)x*x,n,ni);if(x==m1){ok=1;break;}}if(!ok)return 0;}return 1;}
static void radix(const double*x,double*o,size_t n){std::vector<W>a(n),b(n);std::vector<uint32_t>h(8*2048);for(size_t i=0;i<n;i++){W v;memcpy(&v,x+i,8);v^=(W)((int64_t)v>>63)|1ull<<63;a[i]=v;for(int p=0;p<6;p++)h[p*2048+((v>>(11*p))&2047)]++;}
  for(int p=0;p<6;p++){uint32_t*c=&h[p*2048],s=0;bool triv=false;for(int i=0;i<2048;i++){if(c[i]==n)triv=true;uint32_t q=c[i];c[i]=s;s+=q;}if(triv)continue;for(size_t i=0;i<n;i++)b[c[(a[i]>>(11*p))&2047]++]=a[i];a.swap(b);}
  for(size_t i=0;i<n;i++){W v=a[i];v^=(v>>63)?1ull<<63:~0ull;memcpy(o+i,&v,8);}}
// The same, stable, carrying each element's index, -0e0 keyed as 0e0 (they compare the Same) and NaN last
static void radixIdx(const double*x,std::vector<uint32_t>&order,size_t n){struct E{W k;uint32_t i;};std::vector<E>a(n),b(n);std::vector<uint32_t>h(6*2048);
  for(size_t i=0;i<n;i++){double q=x[i]+0.0;W v;if(q!=q)v=~0ull;else{memcpy(&v,&q,8);v^=(W)((int64_t)v>>63)|1ull<<63;}a[i]={v,(uint32_t)i};for(int p=0;p<6;p++)h[p*2048+((v>>(11*p))&2047)]++;}
  for(int p=0;p<6;p++){uint32_t*c=&h[p*2048],s=0;bool triv=false;for(int i=0;i<2048;i++){if(c[i]==n)triv=true;uint32_t q=c[i];c[i]=s;s+=q;}if(triv)continue;for(size_t i=0;i<n;i++)b[c[(a[i].k>>(11*p))&2047]++]=a[i];a.swap(b);}
  order.resize(n);for(size_t i=0;i<n;i++)order[i]=a[i].i;}
int main(){gmp_randstate_t rs;gmp_randinit_default(rs);mpz_t a,e,m,c;mpz_inits(a,e,m,c,NULL);
 for(int bits:{512,2048}){mpz_urandomb(m,rs,bits);mpz_setbit(m,0);mpz_setbit(m,bits-1);mpz_urandomm(a,rs,m);mpz_urandomm(e,rs,m);V A=imp(a),E=imp(e),N=imp(m),o;double g=best([&]{mpz_powm(c,a,e,m);});double t=best([&]{powm(o,A,E,N);});V C=imp(c);C.resize(o.size());printf("expmod %d: montgomery %.3f ms, gmp %.3f ms, %s\n",bits,t,g,C==o?"agree":"DIFFER");}
 mpz_ui_pow_ui(m,2,1279);mpz_sub_ui(m,m,1);{V N=imp(m),E;mpz_sub_ui(e,m,1);E=imp(e);V o;double t=best([&]{powm(o,V{3},E,N);});printf("one 1279-bit Miller-Rabin round %.3f ms (x12 = %.2f)\n",t,12*t);}
 W s=0;double t=best([&]{s=0;for(W i=1;i<=20000;i++)s+=pow64(i,1000003,2305843009213693951ull);});printf("expmod61 x20000 %.3f ms (%llu)\n",t,(unsigned long long)s);
 int k=0;t=best([&]{k=0;volatile W hi=200000;for(W i=1;i<=hi;i++)k+=isp(i);});printf("is-prime 1..200k %.3f ms (%d)\n",t,k);
 t=best([&]{k=0;volatile W lo=1000000000000000000ull;for(W i=lo;i<=lo+4000;i++)k+=isp(i);});printf("is-prime 1e18..+4000 %.3f ms (%d)\n",t,k);
 size_t n=1000000;std::vector<double>x(n),y(n),z(n);for(auto&v:x)v=drand48()-.5;t=best([&]{radix(x.data(),y.data(),n);});double t2=best([&]{z=x;std::sort(z.begin(),z.end());});printf("sort 1M doubles: radix %.2f ms, std::sort %.2f ms, %s\n",t,t2,y==z?"agree":"DIFFER");
 std::vector<uint32_t>ord;t=best([&]{radixIdx(x.data(),ord,n);});bool ok=true;for(size_t i=0;i<n;i++)ok&=x[ord[i]]==z[i];printf("sort 1M doubles, stable with an index: radix %.2f ms, %s\n",t,ok?"agree":"DIFFER");
 // reproducible blocked sum: 8 lanes
 volatile double sk;t=best([&]{double l[8]={};for(size_t i=0;i<n;i+=8)for(int j=0;j<8;j++)l[j]+=x[i+j];double q=0;for(double v:l)q+=v;sk=q;});printf("sum 1M: 8 fixed lanes %.3f ms\n",t);
 t=best([&]{double l[8]={};for(size_t i=0;i<n;i+=8)for(int j=0;j<8;j++)l[j]+=x[i+j]*y[i+j];double q=0;for(double v:l)q+=v;sk=q;});printf("dot 1M: 8 fixed lanes %.3f ms\n",t);
 // xoshiro256** fill
 W S[4]={1,2,3,4};t=best([&]{for(size_t i=0;i<n;i++){W r=S[1]*5;r=(r<<7|r>>57)*9;W u=S[1]<<17;S[2]^=S[0];S[3]^=S[1];S[1]^=S[2];S[0]^=S[3];S[2]^=u;S[3]=S[3]<<45|S[3]>>19;y[i]=(r>>11)*0x1p-53;}});printf("xoshiro 1M doubles %.3f ms\n",t);
 t=best([&]{for(size_t i=0;i<n;i++)y[i]=drand48();});printf("drand48 1M %.3f ms\n",t);
 int q=120;std::vector<double>P(q*q),Q(q*q),R(q*q);for(int i=0;i<q;i++)for(int j=0;j<q;j++){P[i*q+j]=i*j%7+.5;Q[i*q+j]=i+j;}
 t=best([&]{std::fill(R.begin(),R.end(),0);for(int i=0;i<q;i++)for(int k=0;k<q;k++){double p=P[i*q+k];for(int j=0;j<q;j++)R[i*q+j]+=p*Q[k*q+j];}sk=R[607];});printf("matmul 120 i-k-j %.3f ms (%g)\n",t,(double)sk);
 // segmented-free odd sieve
 t=best([&]{size_t M=1000000;std::vector<uint8_t>v(M/2+1,1);for(size_t i=3;i*i<=M;i+=2)if(v[i/2])for(size_t j=i*i;j<=M;j+=2*i)v[j/2]=0;k=1;for(size_t i=3;i<=M;i+=2)k+=v[i/2];});printf("sieve 1M %.3f ms (%d)\n",t,k);
}
