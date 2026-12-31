/* The ceiling for numeric.raku: the same work as plain C loops over double*.
 *
 *     cc -O2 -ffp-contract=off -o numeric-ceiling \
 *         tools/bench/parallel/numeric-ceiling.c -lpthread -lm
 *     ./numeric-ceiling [N] [ROUNDS]
 *
 * Without -ffp-contract=off a compiler may round `a*b + c` once, where Raku
 * rounds twice; the two answers differ in the last bits.
 *
 * A row is one form of numeric.raku, on 1, 4 and 10 threads over equal slices,
 * best of ROUNDS, in milliseconds. The sums are added in order inside a slice,
 * so on one thread they are the sum Raku asks for. `fresh` rows write into
 * memory just asked for, as `my num @c = ...` does: the pages it touches for
 * the first time are part of the cost. The others write into memory in use.
 */
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <time.h>

static long N = 10000000;
static double *a, *b, *c;
static long *ia, *ib, *ic;

typedef struct { long lo, hi; double d; long l; } slice;

#define LOOP for (long i = s->lo; i < s->hi; i++)
static void mul(slice *s)   { LOOP c[i] = a[i] * b[i]; }
static void axpy(slice *s)  { LOOP c[i] = 2 * a[i] + b[i]; }
static void root(slice *s)  { LOOP c[i] = sqrt(a[i] + 3); }
static void poly(slice *s)  { LOOP c[i] = a[i] * a[i] * 2 + a[i] * 3 + 1; }
static void imul(slice *s)  { LOOP ic[i] = ia[i] * ib[i]; }
static void sum(slice *s)   { double d = 0; LOOP d += a[i]; s->d = d; }
static void dot(slice *s)   { double d = 0; LOOP d += a[i] * b[i]; s->d = d; }
static void dist(slice *s)  { double d = 0; LOOP d += fabs(a[i] - b[i]); s->d = d; }
static void max(slice *s)   { double d = a[s->lo]; LOOP if (a[i] > d) d = a[i]; s->d = d; }
static void isum(slice *s)  { long d = 0; LOOP d += ia[i]; s->l = d; }

static const struct { const char *name; void (*f)(slice *); int fresh; } forms[] = {
    {"mul-into", mul, 0}, {"mul-num (fresh)", mul, 1},
    {"axpy", axpy, 0}, {"axpy (fresh)", axpy, 1},
    {"sqrt-chain", root, 0}, {"poly", poly, 0}, {"int-mul-into", imul, 0},
    {"sum", sum, 0}, {"max", max, 0}, {"int-sum", isum, 0},
    {"dot-hyper", dot, 0}, {"dist", dist, 0},
};

typedef struct { void (*f)(slice *); slice s; } job;
static void *work(void *p) { job *j = p; j->f(&j->s); return NULL; }

static double now(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1e3 + ts.tv_nsec / 1e6;
}

static double *map(void) {
    void *p = mmap(NULL, N * 8, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    if (p == MAP_FAILED) { perror("mmap"); exit(1); }
    return p;
}

int main(int argc, char **argv) {
    if (argc > 1) N = atol(argv[1]);
    int rounds = argc > 2 ? atoi(argv[2]) : 9;
    if (N < 10 || rounds < 1) { fprintf(stderr, "usage: numeric-ceiling [N] [ROUNDS]\n"); return 2; }
    a = map(); b = map(); double *kept = map();
    ia = malloc(N * 8); ib = malloc(N * 8); ic = malloc(N * 8);
    for (long i = 0; i < N; i++) {
        a[i] = i * 1e-7; b[i] = i * -1e-7; kept[i] = 0;
        ia[i] = i; ib[i] = i - 7; ic[i] = 0;
    }
    static const int ways[] = {1, 4, 10};
    printf("%-18s %10s %10s %10s\n", "ms", "1 thread", "4", "10");
    double keep = 0;
    for (size_t k = 0; k < sizeof forms / sizeof *forms; k++) {
        printf("%-18s", forms[k].name);
        for (int w = 0; w < 3; w++) {
            double best = 1e300;
            for (int r = 0; r < rounds; r++) {
                int t = ways[w];
                job j[10];
                pthread_t th[10];
                c = kept;
                double t0 = now();
                if (forms[k].fresh) c = map();
                for (int q = 0; q < t; q++) {
                    j[q].f = forms[k].f;
                    j[q].s = (slice){N * q / t, N * (q + 1) / t, 0, 0};
                    if (q) pthread_create(&th[q], NULL, work, &j[q]);
                }
                work(&j[0]);
                for (int q = 1; q < t; q++) pthread_join(th[q], NULL);
                double dt = now() - t0;
                if (dt < best) best = dt;
                for (int q = 0; q < t; q++) keep += j[q].s.d + (double)j[q].s.l;
                keep += c[N / 2] + (double)ic[N / 2];
                if (forms[k].fresh) munmap(c, N * 8);
            }
            printf(" %10.2f", best);
        }
        printf("\n");
    }
    fprintf(stderr, "(checksum %g)\n", keep);
    return 0;
}
