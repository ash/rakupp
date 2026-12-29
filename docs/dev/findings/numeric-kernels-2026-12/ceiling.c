#include <gmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>
static double now(){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return t.tv_sec*1e3+t.tv_nsec/1e6;}
#define T(name,code) {double best_=1e18;for(int r_=0;r_<5;r_++){double t=now();code;t=now()-t;if(t<best_)best_=t;}printf("%-12s %.3f ms\n",name,best_);}
static gmp_randstate_t rs; static void digs(mpz_t z,int n){mpz_t m;mpz_init(m);mpz_ui_pow_ui(m,10,n);mpz_urandomm(z,rs,m);mpz_clear(m);}
static int cmp(const void*a,const void*b){double x=*(double*)a,y=*(double*)b;return x<y?-1:x>y;}
static volatile int isp_;
int main(){gmp_randinit_default(rs);mpz_t a,b,c,m,e;mpz_inits(a,b,c,m,e,NULL);
digs(a,100000);digs(b,100000);T("mul100k",mpz_mul(c,a,b));
digs(a,40000);digs(b,20000);T("div200k",mpz_tdiv_q(c,a,b));
digs(a,40000);digs(b,40000);T("gcd40k",mpz_gcd(c,a,b));
digs(m,617);mpz_setbit(m,0);digs(a,617);digs(e,617);T("expmod2048",mpz_powm(c,a,e,m));
digs(m,154);mpz_setbit(m,0);digs(a,154);digs(e,154);T("expmod512x10",for(int i=0;i<10;i++)mpz_powm(c,a,e,m));
mpz_ui_pow_ui(a,2,1279);mpz_sub_ui(a,a,1);T("prime1279",isp_=mpz_probab_prime_p(a,12));
T("fact20k",mpz_fac_ui(c,20000);char*s=mpz_get_str(NULL,10,c);free(s));
mpz_ui_pow_ui(a,2,1000000);T("pow1M+str",mpz_ui_pow_ui(a,2,1000000);char*s=mpz_get_str(NULL,10,a);free(s));
int N=1000000;double*x=malloc(8*N),*y=malloc(8*N),*z=malloc(8*N);for(int i=0;i<N;i++){x[i]=drand48();y[i]=drand48();}
volatile double sink;T("sum",double s=0;for(int i=0;i<N;i++)s+=x[i];sink=s);T("dot",double s=0;for(int i=0;i<N;i++)s+=x[i]*y[i];sink=s);
T("max",double s=x[0];for(int i=0;i<N;i++)s=x[i]>s?x[i]:s;sink=s);
T("axpy",for(int i=0;i<N;i++)z[i]=2*x[i]+y[i];sink=z[5]);T("sin",for(int i=0;i<N;i++)z[i]=sin(x[i]);sink=z[5]);T("log",for(int i=0;i<N;i++)z[i]=log(x[i]);sink=z[5]);
T("sort",memcpy(z,x,8*N);qsort(z,N,8,cmp));
int n=120;static double A[120][120],B[120][120],C[120][120];for(int i=0;i<n;i++)for(int j=0;j<n;j++){A[i][j]=i*j%7+.5;B[i][j]=i+j;}
T("matmul120",for(int i=0;i<n;i++)for(int j=0;j<n;j++){double s=0;for(int k=0;k<n;k++)s+=A[i][k]*B[k][j];C[i][j]=s;}sink=C[5][7]);
}
