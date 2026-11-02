#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <pthread.h>
#include <unistd.h>
#include <time.h>

typedef unsigned __int128 u128;

typedef struct {
    u128     lo;     
    uint64_t hi;  
    uint64_t count; 
    int      error;  
} Acc;

typedef struct {
    const char *begin, *end;
    Acc acc;
    unsigned delay;  
} Task;

static int is_ws(char c){ return c==' ' || c=='\n' || c=='\r' || c=='\t'; }

static int hexval(char c){
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static void acc_add(Acc *a, u128 v){
    a->lo += v;
    if (a->lo < v) a->hi++;     
    a->count++;
}

static void *worker(void *arg){
    Task *t = arg;
    if (t->delay) sleep(t->delay);
    const char *p = t->begin;
    while (p < t->end) {
        while (p < t->end && is_ws(*p)) p++;
        if (p >= t->end) break;
        const char *q = p;
        while (q < t->end && !is_ws(*q)) q++;

        const char *d = p;
        if (q - d >= 2 && d[0] == '0' && (d[1] == 'x' || d[1] == 'X')) d += 2;
        if (d == q || q - d > 32) { t->acc.error = 1; return NULL; }

        u128 v = 0;
        for (; d < q; d++) {
            int h = hexval(*d);
            if (h < 0) { t->acc.error = 1; return NULL; }
            v = (v << 4) | (u128)h;
        }
        acc_add(&t->acc, v);
        p = q;
    }
    return NULL;
}

static Acc total;
static int first_chunk = 1;

static int process(const char *buf, size_t len, int threads, unsigned delay){
    if (threads == 0) {            
        Task t = {0};
        t.begin = buf; t.end = buf + len;
        worker(&t);
        if (t.acc.error) { fprintf(stderr, "Некорректное число в файле\n"); return -1; }
        total.lo += t.acc.lo;
        if (total.lo < t.acc.lo) total.hi++;
        total.hi += t.acc.hi;
        total.count += t.acc.count;
        return 0;
    }
    Task *tasks = calloc((size_t)threads, sizeof *tasks);
    pthread_t *tid = calloc((size_t)threads, sizeof *tid);
    int *started = calloc((size_t)threads, sizeof *started);
    size_t *b = calloc((size_t)threads + 1, sizeof *b);
    if (!tasks || !tid || !started || !b) { perror("calloc"); return -1; }

    b[0] = 0; b[threads] = len;
    for (int i = 1; i < threads; i++) {
        size_t c = len * (size_t)i / (size_t)threads;
        while (c < len && !is_ws(buf[c])) c++;
        b[i] = c;
    }

    int rc = 0;
    for (int i = 0; i < threads; i++) {
        tasks[i].begin = buf + b[i];
        tasks[i].end   = buf + b[i+1];
        tasks[i].delay = first_chunk ? delay : 0;
        int e = pthread_create(&tid[i], NULL, worker, &tasks[i]);
        if (e) { fprintf(stderr, "pthread_create: %s\n", strerror(e)); rc = -1; break; }
        started[i] = 1;
    }
    first_chunk = 0;

    for (int i = 0; i < threads; i++) {
        if (!started[i]) continue;
        pthread_join(tid[i], NULL);
        if (tasks[i].acc.error) { fprintf(stderr, "Некорректное число в файле\n"); rc = -1; }
        total.lo += tasks[i].acc.lo;
        if (total.lo < tasks[i].acc.lo) total.hi++;
        total.hi    += tasks[i].acc.hi;
        total.count += tasks[i].acc.count;
    }
    free(tasks); free(tid); free(started); free(b);
    return rc;
}

static int divide(uint64_t hi, u128 lo, uint64_t n, u128 *q, uint64_t *r){
    uint64_t qh = hi / n, rem = hi % n;
    if (qh != 0) return -1;                
    u128 cur = ((u128)rem << 64) | (uint64_t)(lo >> 64);
    uint64_t q1 = (uint64_t)(cur / n); rem = (uint64_t)(cur % n);
    cur = ((u128)rem << 64) | (uint64_t)lo;
    uint64_t q0 = (uint64_t)(cur / n); rem = (uint64_t)(cur % n);
    *q = ((u128)q1 << 64) | q0;
    *r = rem;
    return 0;
}

static void print_u128(u128 v, int hex){
    char s[48]; int i = 47; s[i] = '\0';
    if (v == 0) s[--i] = '0';
    unsigned base = hex ? 16 : 10;
    while (v) { s[--i] = "0123456789ABCDEF"[(unsigned)(v % base)]; v /= base; }
    fputs(s + i, stdout);
}

static void usage(const char *p){
    fprintf(stderr, "Использование: %s -t <потоков> -m <память, КБ> [-d <сек>] <файл>\n", p);
}

int main(int argc, char **argv){
    long threads = 0, mem_kb = 0, delay = 0; int opt;
    while ((opt = getopt(argc, argv, "t:m:d:")) != -1) {
        switch (opt) {
            case 't': threads = atol(optarg); break;
            case 'm': mem_kb  = atol(optarg); break;
            case 'd': delay   = atol(optarg); break;
            default: usage(argv[0]); return 1;
        }
    }

    struct timespec t0, t1;
    clock_gettime(CLOCK_MONOTONIC, &t0);

    if (threads < 0 || mem_kb < 1 || optind >= argc) { usage(argv[0]); return 1; }

    FILE *f = fopen(argv[optind], "rb");
    if (!f) { perror("fopen"); return 1; }

    size_t cap = (size_t)mem_kb * 1024;
    char *buf = malloc(cap + 1);
    if (!buf) { perror("malloc"); fclose(f); return 1; }

    size_t have = 0; int eof = 0;
    while (!eof) {
        size_t want = cap - have;
        size_t n = fread(buf + have, 1, want, f);
        if (n < want) {
            if (ferror(f)) { perror("fread"); free(buf); fclose(f); return 1; }
            eof = 1;
        }
        have += n;

        size_t use = have;
        if (!eof) {                      
            while (use > 0 && !is_ws(buf[use-1])) use--;
            if (use == 0) { fprintf(stderr, "Слишком мало памяти (-m)\n"); free(buf); fclose(f); return 1; }
        }
        if (process(buf, use, (int)threads, (unsigned)delay) != 0) { free(buf); fclose(f); return 1; }
        memmove(buf, buf + use, have - use);
        have -= use;
    }
    free(buf); fclose(f);

    if (total.count == 0) { fprintf(stderr, "Файл не содержит чисел\n"); return 1; }

    u128 q; uint64_t r;
    if (divide(total.hi, total.lo, total.count, &q, &r) != 0) { fprintf(stderr, "Ошибка деления\n"); return 1; }
    if (r >= total.count - r) q++;          

    clock_gettime(CLOCK_MONOTONIC, &t1);
    double ms = (t1.tv_sec - t0.tv_sec) * 1000.0 + (t1.tv_nsec - t0.tv_nsec) / 1e6;
    printf("Время (мс): %.3f\n", ms);

    printf("Чисел: %llu\nСреднее (hex): 0x", (unsigned long long)total.count);
    print_u128(q, 1);
    printf("\nСреднее (dec): ");
    print_u128(q, 0);
    printf("\n");
    return 0;
}