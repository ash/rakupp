#include "BigInt.h"
#include <gmp.h>
#include <cstdio>
#include <time.h>
#include <random>
#include <algorithm>
#include <cstdlib>
using namespace rakupp;
static double now(){timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return t.tv_sec*1e3+t.tv_nsec/1e6;}
template<class F>double best(int n,F f){double b=1e18;for(int i=0;i<9;i++){double t=now();for(int k=0;k<n;k++)f();b=std::min(b,(now()-t)/n);}return b;}
int main(){std::mt19937 g(1);auto rnd=[&](size_t l){BigInt a;a.mag.resize(l);for(auto&x:a.mag)x=g()%BigInt::BASE;a.mag.back()=1+g()%(BigInt::BASE-1);a.sign=1;return a;};
 printf("%8s %10s %10s %10s %10s %10s %10s %10s %10s\n","digits","print1e9","bin->1e9","1e9->bin","gmp print","add 1e9","gmp add","mul 1e9","gmp mul");
 for(size_t d:{40,100,1000,16326,38170,261211}){size_t l=(d+8)/9;BigInt a=rnd(l),b=rnd(l);auto w=a.toBinary();size_t sk=0;int n=d<2000?1000:d<50000?20:1;
  mpz_t x,y,z;mpz_inits(x,y,z,NULL);mpz_set_str(x,a.toString().c_str(),10);mpz_set_str(y,b.toString().c_str(),10);
  double p=best(n,[&]{sk+=a.toString().size();}),f=best(n,[&]{sk+=BigInt::fromBinary(w.data(),w.size(),1).mag.size();}),t=best(n,[&]{sk+=a.toBinary().size();});
  double gp=best(n,[&]{char*s=mpz_get_str(NULL,10,x);sk+=s[0];free(s);}),ad=best(n,[&]{sk+=(a+b).mag.size();}),ga=best(n,[&]{mpz_add(z,x,y);sk+=mpz_size(z);}),mu=best(n,[&]{sk+=(a*b).mag.size();}),gm=best(n,[&]{mpz_mul(z,x,y);sk+=mpz_size(z);});
  printf("%8zu %10.5f %10.5f %10.5f %10.5f %10.5f %10.5f %10.5f %10.5f  %zu\n",d,p,f,t,gp,ad,ga,mu,gm,sk&1);}
}
