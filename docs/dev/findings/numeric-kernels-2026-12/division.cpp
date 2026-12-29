#include "BigInt.h"
#include <cstdio>
#include <time.h>
#include <random>
#include <algorithm>
using namespace rakupp;
static double now(){timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return t.tv_sec*1e3+t.tv_nsec/1e6;}
static BigInt shr(const BigInt&a,size_t k){BigInt r=a;if(r.mag.size()<=k)return BigInt();r.mag.erase(r.mag.begin(),r.mag.begin()+k);r.trim();return r;}
static BigInt shl(const BigInt&a,size_t k){if(a.isZero())return a;BigInt r;r.sign=a.sign;r.mag.assign(a.mag.size()+k,0);std::copy(a.mag.begin(),a.mag.end(),r.mag.begin()+k);return r;}
static BigInt powB(size_t k){return shl(BigInt(1),k);}
// about BASE^(2n)/b, n = limbs of b
static BigInt recip(const BigInt&b){size_t n=b.mag.size();if(n<=40){BigInt q,r;BigInt::divmod(powB(2*n),b,q,r);return q;}
  size_t h=n/2+2;BigInt top=shr(b,n-h);BigInt x0=recip(top);              // ~ B^(2h)/top
  BigInt x=shl(x0,n-h);BigInt e=powB(2*n)-b*x;                            // error, scaled by B^(2n)
  // x += x*e / B^(2n), on the leading parts only
  BigInt c=shr(x0*shr(e,n-h),2*h-(n-h)+ (n-h)- (n-h)); (void)c;
  return x+shr(x*e,2*n);}
static void nd(const BigInt&a,const BigInt&b,BigInt&q,BigInt&r){size_t n=b.mag.size();BigInt x=recip(b);q=BigInt();r=BigInt();
  size_t m=a.mag.size();size_t blocks=(m+n-1)/n;for(size_t i=blocks;i-->0;){BigInt chunk;size_t lo=i*n,hi=std::min(m,lo+n);chunk.mag.assign(hi-lo,0);std::copy(a.mag.begin()+lo,a.mag.begin()+hi,chunk.mag.begin());chunk.sign=1;chunk.trim();
    BigInt cur=shl(r,n)+chunk;BigInt qq=shr(cur*x,2*n);BigInt rr=cur-qq*b;while(rr.sign<0){rr=rr+b;qq=qq-BigInt(1);}while(BigInt::cmp(rr,b)>=0){rr=rr-b;qq=qq+BigInt(1);}
    q=shl(q,n)+qq;r=rr;}}
// Knuth's algorithm D over flat base-1e9 arrays, nothing allocated per limb
static void flat(const BigInt&a,const BigInt&b,BigInt&q,BigInt&r){const uint64_t B=BigInt::BASE;size_t n=b.mag.size(),m=a.mag.size();uint64_t f=B/(b.mag.back()+1ull);
  std::vector<uint32_t>u(m+1),v(n);uint64_t c=0;for(size_t i=0;i<m;i++){uint64_t t=a.mag[i]*f+c;c=t/B;u[i]=t-c*B;}u[m]=c;c=0;for(size_t i=0;i<n;i++){uint64_t t=b.mag[i]*f+c;c=t/B;v[i]=t-c*B;}
  q=BigInt();q.mag.assign(m-n+1,0);q.sign=1;for(size_t j=m-n+1;j-->0;){uint64_t t=u[j+n]*B+u[j+n-1],h=t/v[n-1],l=t-h*v[n-1];while(h>=B||h*v[n-2]>l*B+u[j+n-2]){h--;l+=v[n-1];if(l>=B)break;}
    uint64_t cy=0;for(size_t i=0;i<n;i++){uint64_t p=h*v[i]+cy;cy=p/B;uint32_t d=(uint32_t)(p-cy*B);uint32_t x=u[i+j];if(x<d){u[i+j]=x+(uint32_t)B-d;cy++;}else u[i+j]=x-d;}
    int64_t top=(int64_t)u[j+n]-(int64_t)cy;if(top<0){h--;uint32_t k=0;for(size_t i=0;i<n;i++){uint32_t s=u[i+j]+v[i]+k;k=s>=B;u[i+j]=k?s-(uint32_t)B:s;}top+=k;}u[j+n]=(uint32_t)top;q.mag[j]=(uint32_t)h;}
  q.trim();r=BigInt();r.mag.assign(n,0);r.sign=1;c=0;for(size_t i=n;i-->0;){uint64_t t=c*B+u[i];r.mag[i]=t/f;c=t%f;}r.trim();}
int main(){std::mt19937 g(1);auto rnd=[&](size_t l){BigInt a;a.mag.resize(l);for(auto&x:a.mag)x=g()%BigInt::BASE;a.mag.back()=1+g()%(BigInt::BASE-1);a.sign=1;return a;};
 for(size_t d:{100,300,1000,2000,4000,8000,20000,64000}){size_t n=d/9;BigInt a=rnd(2*n),b=rnd(n),q,r,q2,r2,q3,r3;double o=1e9,w=1e9,z=1e9;for(int i=0;i<3;i++){double t=now();BigInt::divmod(a,b,q,r);o=std::min(o,now()-t);t=now();nd(a,b,q2,r2);w=std::min(w,now()-t);t=now();flat(a,b,q3,r3);z=std::min(z,now()-t);}
  printf("%zu/%zu digits: now %.3f ms, flat %.3f ms, Newton %.3f ms, %s\n",2*d,d,o,z,w,BigInt::cmp(q,q2)==0&&BigInt::cmp(r,r2)==0&&BigInt::cmp(q,q3)==0&&BigInt::cmp(r,r3)==0?"agree":"DIFFER");}
 BigInt x=rnd(38170/9);double w=1e9;for(int i=0;i<3;i++){double t=now();auto v=x.toBinary();w=std::min(w,now()-t);}printf("toBinary 38k digits %.3f ms\n",w);}
