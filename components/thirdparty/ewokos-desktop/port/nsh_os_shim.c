/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * POSIX/musl compatibility shims + runtime setup for the upstream Rust NSH
 * runtime (/bin/nsh) running on the OS-Anything EL0 microkernel profile.
 */

#define _GNU_SOURCE 1

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <math.h>
#include <poll.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/types.h>
#include <sys/uio.h>
#include <sys/utsname.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "fs.h"
#include "libuser.h"

extern void mk_sleep(unsigned long ms);
extern void mk_exit(int code) __attribute__((noreturn));
extern void mk_yield(void);

/* ---- runtime heap arena -------------------------------------------------- */

/* Large static arena handed to musl's oldmalloc backend.  It lives in the
 * extended user data region and is demand-paged by the microkernel, so only
 * touched pages consume physical memory. */
#define NSH_MUSL_HEAP_BYTES (96UL * 1024UL * 1024UL)
static unsigned char g_nsh_heap[NSH_MUSL_HEAP_BYTES]
    __attribute__((aligned(4096)));

unsigned char *oa_musl_heap_region(unsigned long *size) {
    if (size) *size = (unsigned long)sizeof(g_nsh_heap);
    return g_nsh_heap;
}

/* ---- TLS setup ----------------------------------------------------------- */

extern unsigned char __ewok_tdata_start[];
extern unsigned char __ewok_tdata_end[];
extern unsigned char __ewok_tbss_end[];
extern unsigned char __preinit_array_start[];
extern unsigned char __preinit_array_end[];
extern unsigned char __init_array_start[];
extern unsigned char __init_array_end[];

#define NSH_TLS_OFFSET 64u
static unsigned char g_nsh_tls_block[65536] __attribute__((aligned(64)));

extern unsigned long __oa_musl_tcb_size(void);
extern int __oa_musl_bind_main_tls(void *tcb);

int osa_tls_init(void) {
    uintptr_t tdata_start = (uintptr_t)__ewok_tdata_start;
    uintptr_t tdata_end = (uintptr_t)__ewok_tdata_end;
    uintptr_t tbss_end = (uintptr_t)__ewok_tbss_end;
    size_t tdata_size =
        tdata_end >= tdata_start ? (size_t)(tdata_end - tdata_start) : 0;
    size_t tls_memsz =
        tbss_end >= tdata_start ? (size_t)(tbss_end - tdata_start) : 0;
    size_t tcb_size = (size_t)__oa_musl_tcb_size();
    if (tcb_size == 0) {
        return -1;
    }
    uintptr_t base = (uintptr_t)g_nsh_tls_block;
    uintptr_t end = base + sizeof(g_nsh_tls_block);
    /* Rust TLSDESC relocations resolve TLS symbols relative to the thread
     * pointer with a 64-byte TP offset; musl keeps its struct pthread TCB
     * immediately below the thread pointer.  Put both in one block so
     * __pthread_self()/errno and Rust's static TLS stay coherent. */
    uintptr_t tp = (base + tcb_size + 63u) & ~(uintptr_t)63u;
    if (tp < base + tcb_size ||
        NSH_TLS_OFFSET + tls_memsz + 64u > (size_t)(end - tp)) {
        return -1;
    }
    memset(g_nsh_tls_block, 0, sizeof(g_nsh_tls_block));
    if (tdata_size > 0) {
        memcpy((void *)(tp + NSH_TLS_OFFSET), __ewok_tdata_start,
               tdata_size);
    }
    if (__oa_musl_bind_main_tls((void *)(tp - tcb_size)) != 0) {
        return -1;
    }
    return 0;
}

void osa_run_init_array(void) {
    typedef void (*init_fn_t)(void);
    size_t pre_n = (size_t)(__preinit_array_end - __preinit_array_start) /
                   sizeof(init_fn_t);
    size_t init_n = (size_t)(__init_array_end - __init_array_start) /
                    sizeof(init_fn_t);
    init_fn_t *pre = (init_fn_t *)__preinit_array_start;
    init_fn_t *init = (init_fn_t *)__init_array_start;
    for (size_t i = 0; i < pre_n; i++) {
        if (pre[i]) pre[i]();
    }
    for (size_t i = 0; i < init_n; i++) {
        if (init[i]) init[i]();
    }
}

/* ---- file I/O ------------------------------------------------------------ */

int open64(const char *path, int flags, ...) {
    mode_t mode = 0;
    if (flags & O_CREAT) {
        va_list ap;
        va_start(ap, flags);
        mode = (mode_t)va_arg(ap, int);
        va_end(ap);
    }
    return open(path, flags, (int)mode);
}

int openat64(int dirfd, const char *path, int flags, ...) {
    mode_t mode = 0;
    if (flags & O_CREAT) {
        va_list ap;
        va_start(ap, flags);
        mode = (mode_t)va_arg(ap, int);
        va_end(ap);
    }
    (void)dirfd;
    return open(path, flags, (int)mode);
}

ssize_t pread64(int fd, void *buf, size_t len, off_t off) {
    return pread(fd, buf, len, off);
}

ssize_t pwrite64(int fd, const void *buf, size_t len, off_t off) {
    return pwrite(fd, buf, len, off);
}

off_t lseek64(int fd, off_t off, int whence) {
    return lseek(fd, off, whence);
}

int ftruncate64(int fd, off_t len) { return ftruncate(fd, len); }
int truncate64(const char *path, off_t len) { return truncate(path, len); }
int fdatasync(int fd) {
    (void)fd;
    return 0;
}

char *getwd(char *buf) { return getcwd(buf, 256); }
int fcntl64(int fd, int cmd, ...) {
    va_list ap;
    va_start(ap, cmd);
    intptr_t arg = va_arg(ap, intptr_t);
    va_end(ap);
    return fcntl(fd, cmd, arg);
}
int ioctl(int fd, int req, ...) {
    (void)fd;
    (void)req;
    errno = ENOTTY;
    return -1;
}
char *realpath(const char *path, char *resolved) {
    if (!path) return NULL;
    char tmp[256];
    if (path[0] == '/') {
        snprintf(tmp, sizeof(tmp), "%s", path);
    } else {
        char cwd[128];
        if (oa_getcwd(cwd, sizeof(cwd)) < 0) return NULL;
        snprintf(tmp, sizeof(tmp), "%s/%s", cwd, path);
    }
    if (resolved) {
        snprintf(resolved, PATH_MAX, "%s", tmp);
        return resolved;
    }
    char *out = (char *)malloc(strlen(tmp) + 1);
    if (out) strcpy(out, tmp);
    return out;
}
/* ---- stat ---------------------------------------------------------------- */

int statx(int dirfd, const char *path, int flags, unsigned int mask,
          struct statx *stx) {
    (void)dirfd;
    (void)flags;
    (void)mask;
    struct stat st;
    if (stat(path, &st) < 0) return -1;
    memset(stx, 0, sizeof(*stx));
    stx->stx_mask = STATX_BASIC_STATS;
    stx->stx_blksize = (uint32_t)st.st_blksize;
    stx->stx_nlink = (uint32_t)st.st_nlink;
    stx->stx_mode = (uint16_t)st.st_mode;
    stx->stx_ino = st.st_ino;
    stx->stx_size = (uint64_t)st.st_size;
    stx->stx_blocks = (uint64_t)st.st_blocks;
    stx->stx_atime.tv_sec = st.st_atim.tv_sec;
    stx->stx_mtime.tv_sec = st.st_mtim.tv_sec;
    stx->stx_ctime.tv_sec = st.st_ctim.tv_sec;
    return 0;
}

/* ---- directory I/O ------------------------------------------------------- */

struct __dirstream {
    int used;
    char path[192];
    unsigned long cursor;
    struct dirent ent;
};

struct dirent *readdir64(DIR *dirp) { return readdir(dirp); }

int readdir_r(DIR *dirp, struct dirent *entry, struct dirent **result) {
    struct dirent *e = readdir(dirp);
    if (!e) {
        if (result) *result = NULL;
        return 0;
    }
    if (entry) *entry = *e;
    if (result) *result = entry;
    return 0;
}

int readdir64_r(DIR *dirp, struct dirent *entry, struct dirent **result) {
    return readdir_r(dirp, entry, result);
}

long telldir(DIR *dirp) {
    struct __dirstream *d = (struct __dirstream *)dirp;
    return d ? (long)d->cursor : 0;
}

void seekdir(DIR *dirp, long loc) {
    struct __dirstream *d = (struct __dirstream *)dirp;
    if (d && loc >= 0) d->cursor = (unsigned long)loc;
}

DIR *fdopendir(int fd) {
    (void)fd;
    errno = ENOSYS;
    return NULL;
}

int getdents(int fd, struct dirent *dirp, size_t count) {
    (void)fd;
    (void)dirp;
    (void)count;
    errno = ENOSYS;
    return -1;
}

int getdents64(int fd, struct dirent *dirp, size_t count) {
    return getdents(fd, dirp, count);
}

/* ---- time ---------------------------------------------------------------- */

int clock_settime(clockid_t clk, const struct timespec *ts) {
    (void)clk;
    (void)ts;
    return 0;
}

clock_t clock(void) {
    long ms = oa_clock_ms();
    return ms < 0 ? 0 : (clock_t)((uint64_t)ms * (CLOCKS_PER_SEC / 1000ULL));
}

/* ---- process/env/signal -------------------------------------------------- */

pid_t getpgrp(void) { return 1; }
pid_t setsid(void) { return 1; }
int setpgid(pid_t pid, pid_t pgid) {
    (void)pid;
    (void)pgid;
    return 0;
}

void __stack_chk_fail(void) { abort(); }

/* ---- pprocess stubs ------------------------------------------------------ */

pid_t vfork(void) { return fork(); }
int execv(const char *path, char *const argv[]) {
    return execve(path, argv, NULL);
}
int execl(const char *path, const char *arg, ...) {
    (void)path;
    (void)arg;
    errno = ENOSYS;
    return -1;
}
#include <sys/resource.h>
pid_t wait4(pid_t pid, int *status, int options, struct rusage *rusage) {
    (void)rusage;
    return waitpid(pid, status, options);
}

/* ---- scheduler, random, misc --------------------------------------------- */

int sched_getaffinity(pid_t pid, size_t cpusetsize, cpu_set_t *mask) {
    (void)pid;
    if (mask && cpusetsize > 0) {
        memset(mask, 0, cpusetsize);
        CPU_ZERO_S(cpusetsize, mask);
        CPU_SET_S(0, cpusetsize, mask);
    }
    return 0;
}
int sched_setaffinity(pid_t pid, size_t cpusetsize, const cpu_set_t *mask) {
    (void)pid;
    (void)cpusetsize;
    (void)mask;
    return 0;
}
int sched_getparam(pid_t pid, struct sched_param *param) {
    (void)pid;
    if (param) param->sched_priority = 0;
    return 0;
}
int sched_getscheduler(pid_t pid) {
    (void)pid;
    return SCHED_OTHER;
}
int sched_setscheduler(pid_t pid, int policy,
                       const struct sched_param *param) {
    (void)pid;
    (void)policy;
    (void)param;
    return 0;
}

static uint64_t g_rand_state = 0x9e3779b97f4a7c15ULL;
static uint64_t next_rand(void) {
    uint64_t x = g_rand_state;
    if (x == 0) x = 0x9e3779b97f4a7c15ULL;
    x ^= x << 13;
    x ^= x >> 7;
    x ^= x << 17;
    g_rand_state = x;
    return x;
}

ssize_t getrandom(void *buf, size_t buflen, unsigned int flags) {
    (void)flags;
    unsigned char *p = (unsigned char *)buf;
    size_t done = 0;
    while (done < buflen) {
        uint64_t r = next_rand();
        size_t n = buflen - done;
        if (n > sizeof(r)) n = sizeof(r);
        memcpy(p + done, &r, n);
        done += n;
    }
    return (ssize_t)buflen;
}
int getentropy(void *buf, size_t buflen) {
    if (buflen > 256) {
        errno = EIO;
        return -1;
    }
    return getrandom(buf, buflen, 0) < 0 ? -1 : 0;
}
int getauxval(unsigned long type) {
    (void)type;
    return 0;
}
int prctl(int option, ...) {
    (void)option;
    return 0;
}
int dl_iterate_phdr(int (*cb)(void *, size_t, void *), void *data) {
    (void)cb;
    (void)data;
    return 0;
}

int gethostname(char *name, size_t len) {
    if (!name || len == 0) return -1;
    const char *h = "ewokos";
    size_t n = strlen(h);
    if (n >= len) n = len - 1;
    memcpy(name, h, n);
    name[n] = 0;
    return 0;
}
/* ---- pthread stubs (single-threaded cooperative runtime) ----------------- */

int pthread_mutex_init(pthread_mutex_t *m, const pthread_mutexattr_t *a) {
    (void)m;
    (void)a;
    return 0;
}
int pthread_mutex_destroy(pthread_mutex_t *m) {
    (void)m;
    return 0;
}
int pthread_mutex_lock(pthread_mutex_t *m) {
    (void)m;
    return 0;
}
int pthread_mutex_trylock(pthread_mutex_t *m) {
    (void)m;
    return 0;
}
int pthread_mutex_unlock(pthread_mutex_t *m) {
    (void)m;
    return 0;
}
int pthread_mutex_timedlock(pthread_mutex_t *m, const struct timespec *ts) {
    (void)m;
    (void)ts;
    return 0;
}
int pthread_mutexattr_init(pthread_mutexattr_t *a) {
    (void)a;
    return 0;
}
int pthread_mutexattr_destroy(pthread_mutexattr_t *a) {
    (void)a;
    return 0;
}
int pthread_mutexattr_settype(pthread_mutexattr_t *a, int t) {
    (void)a;
    (void)t;
    return 0;
}
int pthread_mutexattr_setpshared(pthread_mutexattr_t *a, int p) {
    (void)a;
    (void)p;
    return 0;
}
int pthread_mutexattr_setrobust(pthread_mutexattr_t *a, int r) {
    (void)a;
    (void)r;
    return 0;
}
int pthread_cond_init(pthread_cond_t *c, const pthread_condattr_t *a) {
    (void)c;
    (void)a;
    return 0;
}
int pthread_cond_destroy(pthread_cond_t *c) {
    (void)c;
    return 0;
}
int pthread_cond_signal(pthread_cond_t *c) {
    (void)c;
    return 0;
}
int pthread_cond_broadcast(pthread_cond_t *c) {
    (void)c;
    return 0;
}
int pthread_cond_wait(pthread_cond_t *c, pthread_mutex_t *m) {
    (void)c;
    (void)m;
    mk_yield();
    return 0;
}
int pthread_cond_timedwait(pthread_cond_t *c, pthread_mutex_t *m,
                           const struct timespec *ts) {
    (void)c;
    (void)m;
    (void)ts;
    return ETIMEDOUT;
}
int pthread_condattr_init(pthread_condattr_t *a) {
    (void)a;
    return 0;
}
int pthread_condattr_destroy(pthread_condattr_t *a) {
    (void)a;
    return 0;
}
int pthread_condattr_setclock(pthread_condattr_t *a, clockid_t clk) {
    (void)a;
    (void)clk;
    return 0;
}
int pthread_condattr_setpshared(pthread_condattr_t *a, int p) {
    (void)a;
    (void)p;
    return 0;
}
int pthread_rwlock_init(pthread_rwlock_t *l, const pthread_rwlockattr_t *a) {
    (void)l;
    (void)a;
    return 0;
}
int pthread_rwlock_destroy(pthread_rwlock_t *l) {
    (void)l;
    return 0;
}
int pthread_rwlock_rdlock(pthread_rwlock_t *l) {
    (void)l;
    return 0;
}
int pthread_rwlock_wrlock(pthread_rwlock_t *l) {
    (void)l;
    return 0;
}
int pthread_rwlock_tryrdlock(pthread_rwlock_t *l) {
    (void)l;
    return 0;
}
int pthread_rwlock_trywrlock(pthread_rwlock_t *l) {
    (void)l;
    return 0;
}
int pthread_rwlock_unlock(pthread_rwlock_t *l) {
    (void)l;
    return 0;
}
int pthread_once(pthread_once_t *once, void (*fn)(void)) {
    if (once && *once == 0) {
        *once = 1;
        fn();
    }
    return 0;
}
pthread_t pthread_self(void) { return (pthread_t)1; }
#undef pthread_equal
int pthread_equal(pthread_t a, pthread_t b) { return a == b; }
int pthread_attr_init(pthread_attr_t *a) {
    (void)a;
    return 0;
}
int pthread_attr_destroy(pthread_attr_t *a) {
    (void)a;
    return 0;
}
int pthread_attr_setstacksize(pthread_attr_t *a, size_t s) {
    (void)a;
    (void)s;
    return 0;
}
int pthread_attr_getstacksize(const pthread_attr_t *a, size_t *s) {
    (void)a;
    if (s) *s = 0;
    return 0;
}
int pthread_attr_setdetachstate(pthread_attr_t *a, int s) {
    (void)a;
    (void)s;
    return 0;
}
int pthread_attr_setstack(pthread_attr_t *a, void *addr, size_t size) {
    (void)a;
    (void)addr;
    (void)size;
    return 0;
}
int pthread_attr_getstack(const pthread_attr_t *a, void **addr, size_t *size) {
    (void)a;
    if (addr) *addr = NULL;
    if (size) *size = 0;
    return 0;
}
int pthread_attr_getguardsize(const pthread_attr_t *a, size_t *size) {
    (void)a;
    if (size) *size = 0;
    return 0;
}
int pthread_getattr_np(pthread_t t, pthread_attr_t *a) {
    (void)t;
    (void)a;
    return 0;
}
int pthread_setname_np(pthread_t t, const char *name) {
    (void)t;
    (void)name;
    return 0;
}
int pthread_create(pthread_t *t, const pthread_attr_t *a,
                   void *(*fn)(void *), void *arg) {
    (void)t;
    (void)a;
    (void)fn;
    (void)arg;
    return EAGAIN;
}
int pthread_join(pthread_t t, void **ret) {
    (void)t;
    if (ret) *ret = NULL;
    return 0;
}
int pthread_detach(pthread_t t) {
    (void)t;
    return 0;
}
_Noreturn void pthread_exit(void *ret) {
    (void)ret;
    mk_exit(0);
}
#ifndef NSH_PTHREAD_KEYS
#define NSH_PTHREAD_KEYS 32
#endif
static void *g_pthread_keys[NSH_PTHREAD_KEYS];
int pthread_key_create(pthread_key_t *key, void (*dtor)(void *)) {
    (void)dtor;
    if (!key) return EINVAL;
    for (int i = 0; i < NSH_PTHREAD_KEYS; i++) {
        if (g_pthread_keys[i] == NULL) {
            g_pthread_keys[i] = (void *)(uintptr_t)(i + 1);
            *key = (pthread_key_t)i;
            return 0;
        }
    }
    return EAGAIN;
}
int pthread_key_delete(pthread_key_t key) {
    if (key < NSH_PTHREAD_KEYS) g_pthread_keys[key] = NULL;
    return 0;
}
void *pthread_getspecific(pthread_key_t key) {
    (void)key;
    return NULL;
}
int pthread_setspecific(pthread_key_t key, const void *value) {
    (void)key;
    (void)value;
    return 0;
}

/* ---- misc libc helpers --------------------------------------------------- */

void *reallocarray(void *ptr, size_t nmemb, size_t size) {
    if (size != 0 && nmemb > (size_t)-1 / size) {
        errno = ENOMEM;
        return NULL;
    }
    return realloc(ptr, nmemb * size);
}

__attribute__((__weak__))
double strtod(const char *nptr, char **endptr) {
    const char *p = nptr;
    while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r' ||
           *p == '\f' || *p == '\v') {
        p++;
    }
    int sign = 1;
    if (*p == '-') {
        sign = -1;
        p++;
    } else if (*p == '+') {
        p++;
    }
    double value = 0.0;
    int digits = 0;
    while (*p >= '0' && *p <= '9') {
        value = value * 10.0 + (double)(*p - '0');
        p++;
        digits++;
    }
    if (*p == '.') {
        double frac = 0.1;
        p++;
        while (*p >= '0' && *p <= '9') {
            value += (double)(*p - '0') * frac;
            frac *= 0.1;
            p++;
            digits++;
        }
    }
    if (digits == 0) {
        if (endptr) {
            *endptr = (char *)nptr;
        }
        return 0.0;
    }
    if (*p == 'e' || *p == 'E') {
        const char *exp_start = p;
        p++;
        int esign = 1;
        if (*p == '-') {
            esign = -1;
            p++;
        } else if (*p == '+') {
            p++;
        }
        int exp = 0;
        int edigits = 0;
        while (*p >= '0' && *p <= '9') {
            exp = exp * 10 + (*p - '0');
            p++;
            edigits++;
        }
        if (edigits == 0) {
            p = exp_start;
        } else {
            int e = exp * esign;
            while (e > 0) {
                value *= 10.0;
                e--;
            }
            while (e < 0) {
                value /= 10.0;
                e++;
            }
        }
    }
    if (endptr) {
        *endptr = (char *)p;
    }
    return value * (double)sign;
}

/* ---- libm subset (self-contained, IEEE bit helpers) ---------------------- */

static inline uint64_t d2u(double x) {
    uint64_t u;
    memcpy(&u, &x, sizeof(u));
    return u;
}
static inline double u2d(uint64_t u) {
    double x;
    memcpy(&x, &u, sizeof(x));
    return x;
}

__attribute__((__weak__)) float fabsf(float x) {
    return (float)fabs((double)x);
}
__attribute__((__weak__)) double sqrt(double x) {
    if (x <= 0.0) {
        if (x == 0.0) return x;
        return __builtin_nan("");
    }
    return __builtin_sqrt(x);
}
__attribute__((__weak__)) float sqrtf(float x) {
    return (float)sqrt((double)x);
}
__attribute__((__weak__)) double floor(double x) {
    return __builtin_floor(x);
}
__attribute__((__weak__)) float floorf(float x) {
    return (float)floor((double)x);
}
__attribute__((__weak__)) double ceil(double x) {
    return __builtin_ceil(x);
}
__attribute__((__weak__)) float ceilf(float x) {
    return (float)ceil((double)x);
}
__attribute__((__weak__)) float roundf(float x) {
    return (float)(x >= 0.0f ? floorf(x + 0.5f) : ceilf(x - 0.5f));
}
__attribute__((__weak__)) double fmax(double a, double b) {
    if (a != a) return b;
    if (b != b) return a;
    return a > b ? a : b;
}
__attribute__((__weak__)) double fmin(double a, double b) {
    if (a != a) return b;
    if (b != b) return a;
    return a < b ? a : b;
}
__attribute__((__weak__)) float fmaxf(float a, float b) {
    return (float)fmax((double)a, (double)b);
}
__attribute__((__weak__)) float fminf(float a, float b) {
    return (float)fmin((double)a, (double)b);
}

#define NSH_LN2_HI 0.693147180369123816490
#define NSH_LN2_LO 1.90821492927058770002e-10
#define NSH_INV_LN2 1.44269504088896340736
#define NSH_PIO2_HI 1.57079632679489655800
#define NSH_PIO2_LO 6.12323399573676603587e-17
#define NSH_INV_PIO2 0.63661977236758134308
#define NSH_PI 3.14159265358979323846
#define NSH_SQRT2 1.41421356237309504880

static double nsh_scalbn(double x, int n) {
    if (x == 0.0 || n == 0) return x;
    if (n > 1023) n = 1023;
    if (n < -1074) n = -1074;
    while (n > 1023) {
        x *= u2d((uint64_t)(1023 + 1023) << 52);
        n -= 1023;
    }
    while (n < -1022) {
        x *= u2d((uint64_t)1 << 52);
        n += 1022;
    }
    if (n >= -1022 && n <= 1023) {
        x *= u2d((uint64_t)(n + 1023) << 52);
    }
    return x;
}

__attribute__((__weak__)) double exp(double x) {
    if (x != x) return x;
    if (x > 709.782712893384) return u2d(0x7FF0000000000000ULL);
    if (x < -745.1332191019412) return 0.0;
    double t = x * NSH_INV_LN2;
    int k = (int)(t >= 0.0 ? t + 0.5 : t - 0.5);
    double kd = (double)k;
    double r = (x - kd * NSH_LN2_HI) - kd * NSH_LN2_LO;
    double p = 1.0;
    for (int i = 12; i >= 1; i--) p = 1.0 + p * r / (double)i;
    return nsh_scalbn(p, k);
}

__attribute__((__weak__)) float expf(float x) { return (float)exp((double)x); }

__attribute__((__weak__)) double log(double x) {
    if (x != x) return x;
    if (x < 0.0) return __builtin_nan("");
    if (x == 0.0) return -__builtin_inf();
    uint64_t bits = d2u(x);
    int k = 0;
    if ((bits >> 52) == 0) {
        x = nsh_scalbn(x, 54);
        bits = d2u(x);
        k = -54;
    }
    k += (int)((bits >> 52) & 0x7FF) - 1023;
    double m = u2d((bits & 0x000FFFFFFFFFFFFFULL) | (1023ULL << 52));
    if (m > NSH_SQRT2) {
        m *= 0.5;
        k++;
    }
    double y = (m - 1.0) / (m + 1.0);
    double y2 = y * y;
    double sum = 1.0 / 19.0;
    for (int i = 17; i >= 1; i -= 2) sum = 1.0 / (double)i + y2 * sum;
    sum *= y;
    double lnm = 2.0 * sum;
    return (double)k * NSH_LN2_HI + ((double)k * NSH_LN2_LO + lnm);
}
__attribute__((__weak__)) float logf(float x) { return (float)log((double)x); }

__attribute__((__weak__)) double log2(double x) {
    return log(x) * NSH_INV_LN2;
}
__attribute__((__weak__)) float log2f(float x) { return (float)log2((double)x); }
__attribute__((__weak__)) double log10(double x) {
    return log(x) * 0.43429448190325182765;
}
__attribute__((__weak__)) double log1p(double x) {
    if (x <= -1.0) return x == -1.0 ? -__builtin_inf() : __builtin_nan("");
    if (fabs(x) < 1e-4) {
        double x2 = x * x;
        double p = -1.0 / 4.0;
        for (int i = 9; i >= 1; i--) p = -1.0 / (double)(i + 1) + x * p;
        return x + x2 * p;
    }
    return log(1.0 + x);
}
__attribute__((__weak__)) double exp2(double x) {
    return exp(x * NSH_LN2_HI + x * NSH_LN2_LO);
}
__attribute__((__weak__)) float exp2f(float x) { return (float)exp2((double)x); }
__attribute__((__weak__)) double expm1(double x) {
    if (fabs(x) < 1e-4) {
        double p = 1.0 / 12.0;
        for (int i = 11; i >= 2; i--) p = 1.0 / (double)i + x * p;
        return x + x * x * p;
    }
    return exp(x) - 1.0;
}
__attribute__((__weak__)) double pow(double x, double y) {
    if (y == 0.0) return 1.0;
    if (x == 1.0) return 1.0;
    if (x == 0.0) {
        if (y > 0.0) return 0.0;
        return __builtin_inf();
    }
    if (y == (double)(long long)y && fabs(y) < 1e9) {
        long long n = (long long)y;
        bool neg = n < 0;
        unsigned long long un = neg ? (unsigned long long)(-n) : (unsigned long long)n;
        double res = 1.0, base = x;
        while (un) {
            if (un & 1ULL) res *= base;
            base *= base;
            un >>= 1;
        }
        return neg ? 1.0 / res : res;
    }
    if (x < 0.0) return __builtin_nan("");
    return exp2(y * log2(x));
}
__attribute__((__weak__)) float powf(float x, float y) {
    return (float)pow((double)x, (double)y);
}

static double nsh_sin_kernel(double r) {
    double r2 = r * r;
    double p = 1.0 / 39916800.0;
    p = -1.0 / 362880.0 + r2 * p;
    p = 1.0 / 5040.0 + r2 * p;
    p = -1.0 / 120.0 + r2 * p;
    p = 1.0 / 6.0 + r2 * p;
    return r - r * r2 * p;
}
static double nsh_cos_kernel(double r) {
    double r2 = r * r;
    double p = 1.0 / 3628800.0;
    p = -1.0 / 40320.0 + r2 * p;
    p = 1.0 / 720.0 + r2 * p;
    p = -1.0 / 24.0 + r2 * p;
    p = 0.5 + r2 * p;
    return 1.0 - r2 * p;
}
static void nsh_sincos(double x, double *s, double *c) {
    double qf = x * NSH_INV_PIO2;
    long long q = (long long)(qf >= 0.0 ? qf + 0.5 : qf - 0.5);
    double r = (x - (double)q * NSH_PIO2_HI) - (double)q * NSH_PIO2_LO;
    double sk = nsh_sin_kernel(r), ck = nsh_cos_kernel(r);
    switch ((q & 3LL) + 4) {
        case 4: *s = sk; *c = ck; break;
        case 5: *s = ck; *c = -sk; break;
        case 6: *s = -sk; *c = -ck; break;
        default: *s = -ck; *c = sk; break;
    }
}
__attribute__((__weak__)) double sin(double x) {
    double s, c;
    nsh_sincos(x, &s, &c);
    return s;
}
__attribute__((__weak__)) double cos(double x) {
    double s, c;
    nsh_sincos(x, &s, &c);
    return c;
}
__attribute__((__weak__)) float sinf(float x) { return (float)sin((double)x); }
__attribute__((__weak__)) float cosf(float x) { return (float)cos((double)x); }
__attribute__((__weak__)) double tan(double x) {
    double s, c;
    nsh_sincos(x, &s, &c);
    return s / c;
}
__attribute__((__weak__)) float tanf(float x) { return (float)tan((double)x); }

__attribute__((__weak__)) double atan(double x) {
    int neg = 0;
    if (x < 0.0) {
        x = -x;
        neg = 1;
    }
    int inv = 0;
    if (x > 1.0) {
        x = 1.0 / x;
        inv = 1;
    }
    double offset = 0.0;
    if (x > 0.4142135623730950488) {
        offset = 0.7853981633974483096;
        x = (x - 1.0) / (x + 1.0);
    }
    double x2 = x * x;
    double p = 1.0 / 21.0;
    for (int i = 19; i >= 3; i -= 2) p = 1.0 / (double)i + x2 * p;
    double r = offset + x - x * x2 * p;
    if (inv) r = NSH_PIO2_HI + NSH_PIO2_LO - r;
    return neg ? -r : r;
}
__attribute__((__weak__)) float atanf(float x) { return (float)atan((double)x); }
__attribute__((__weak__)) double atan2(double y, double x) {
    if (x == 0.0) {
        if (y > 0.0) return NSH_PIO2_HI;
        if (y < 0.0) return -NSH_PIO2_HI;
        return 0.0;
    }
    double a = atan(y / x);
    if (x > 0.0) return a;
    return y >= 0.0 ? a + NSH_PI : a - NSH_PI;
}
__attribute__((__weak__)) float atan2f(float y, float x) {
    return (float)atan2((double)y, (double)x);
}
__attribute__((__weak__)) double asin(double x) {
    if (x > 1.0 || x < -1.0) return __builtin_nan("");
    if (x == 1.0) return NSH_PIO2_HI;
    if (x == -1.0) return -NSH_PIO2_HI;
    return atan2(x, sqrt(1.0 - x * x));
}
__attribute__((__weak__)) float asinf(float x) { return (float)asin((double)x); }
__attribute__((__weak__)) double acos(double x) {
    if (x > 1.0 || x < -1.0) return __builtin_nan("");
    return NSH_PIO2_HI - asin(x);
}
__attribute__((__weak__)) float acosf(float x) { return (float)acos((double)x); }
__attribute__((__weak__)) double sinh(double x) {
    if (fabs(x) < 1e-5) return x + x * x * x / 6.0;
    double e = exp(x);
    return 0.5 * (e - 1.0 / e);
}
__attribute__((__weak__)) double cosh(double x) {
    double e = exp(x);
    return 0.5 * (e + 1.0 / e);
}
__attribute__((__weak__)) double tanh(double x) {
    if (x > 20.0) return 1.0;
    if (x < -20.0) return -1.0;
    if (fabs(x) < 1e-5) return x - x * x * x / 3.0;
    double e2 = exp(2.0 * x);
    return (e2 - 1.0) / (e2 + 1.0);
}
__attribute__((__weak__)) double asinh(double x) {
    double ax = fabs(x);
    double r = ax > 1e8 ? log(ax) + NSH_LN2_HI : log(ax + sqrt(ax * ax + 1.0));
    return x < 0.0 ? -r : r;
}
__attribute__((__weak__)) double acosh(double x) {
    if (x < 1.0) return __builtin_nan("");
    return log(x + sqrt(x * x - 1.0));
}
__attribute__((__weak__)) double atanh(double x) {
    if (x >= 1.0 || x <= -1.0) return x == 1.0 ? __builtin_inf() :
                                                    x == -1.0 ? -__builtin_inf() :
                                                                __builtin_nan("");
    return 0.5 * log1p(2.0 * x / (1.0 - x));
}
__attribute__((__weak__)) double hypot(double x, double y) {
    x = fabs(x);
    y = fabs(y);
    if (x == 0.0) return y;
    if (y == 0.0) return x;
    double mx = x > y ? x : y;
    double mn = x > y ? y : x;
    double r = mn / mx;
    return mx * sqrt(1.0 + r * r);
}
__attribute__((__weak__)) float hypotf(float x, float y) {
    return (float)hypot((double)x, (double)y);
}
__attribute__((__weak__)) double frexp(double x, int *e) {
    if (x == 0.0 || x != x || x == __builtin_inf() || x == -__builtin_inf()) {
        if (e) *e = 0;
        return x;
    }
    uint64_t bits = d2u(x);
    int exp = (int)((bits >> 52) & 0x7FF);
    uint64_t sign = bits & 0x8000000000000000ULL;
    if (exp == 0) {
        x *= u2d((uint64_t)(1023 + 54) << 52);
        bits = d2u(x);
        exp = (int)((bits >> 52) & 0x7FF) - 54;
        sign = bits & 0x8000000000000000ULL;
    }
    if (e) *e = exp - 1022;
    return u2d(sign | (1022ULL << 52) |
               (bits & 0x000FFFFFFFFFFFFFULL));
}
__attribute__((__weak__)) double modf(double x, double *iptr) {
    double t = x >= 0.0 ? floor(x) : ceil(x);
    if (iptr) *iptr = t;
    return x - t;
}
__attribute__((__weak__)) long lrint(double x) {
    return (long)(x >= 0.0 ? floor(x + 0.5) : ceil(x - 0.5));
}
__attribute__((__weak__)) long lrintf(float x) { return lrint((double)x); }
__attribute__((__weak__)) float modff(float x, float *iptr) {
    double ip = 0.0;
    float r = (float)modf((double)x, &ip);
    if (iptr) *iptr = (float)ip;
    return r;
}
__attribute__((__weak__)) float frexpf(float x, int *e) {
    return (float)frexp((double)x, e);
}
__attribute__((__weak__)) float scalbnf(float x, int n) {
    return (float)scalbn((double)x, n);
}

/* ---- UTC time helpers ---------------------------------------------------- */

static int64_t nsh_days_from_civil(int y, unsigned m, unsigned d) {
    y -= m <= 2;
    const int era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = (unsigned)(y - era * 400);
    const unsigned doy =
        (153 * (m + (m > 2 ? (unsigned)-3 : 9)) + 2) / 5 + d - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return (int64_t)era * 146097 + (int64_t)doe - 719468;
}

static void nsh_civil_from_days(int64_t z, int *y, unsigned *m,
                                unsigned *d) {
    z += 719468;
    const int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    const unsigned doe = (unsigned)(z - era * 146097);
    const unsigned yoe =
        (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    const int64_t yy = (int64_t)yoe + era * 400;
    const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const unsigned mp = (5 * doy + 2) / 153;
    *d = doy - (153 * mp + 2) / 5 + 1;
    *m = (unsigned)(mp < 10 ? mp + 3 : mp - 9);
    *y = (int)(yy + (*m <= 2));
}

struct tm *gmtime_r(const time_t *timep, struct tm *result) {
    if (!timep || !result) return NULL;
    int64_t t = (int64_t)*timep;
    int64_t days = t / 86400;
    int64_t rem = t % 86400;
    if (rem < 0) {
        rem += 86400;
        days--;
    }
    int y = 1970;
    unsigned m = 1, d = 1;
    nsh_civil_from_days(days, &y, &m, &d);
    /* Only write the nine POSIX fields shared with newlib's smaller
     * struct tm; QuickJS allocates it with newlib headers while this shim
     * is compiled with musl headers (which append __tm_gmtoff/__tm_zone). */
    result->tm_sec = (int)(rem % 60);
    result->tm_min = (int)((rem % 3600) / 60);
    result->tm_hour = (int)(rem / 3600);
    result->tm_mday = (int)d;
    result->tm_mon = (int)m - 1;
    result->tm_year = y - 1900;
    int wday = (int)((days + 4) % 7);
    if (wday < 0) wday += 7;
    result->tm_wday = wday;
    result->tm_yday = (int)(days - nsh_days_from_civil(y, 1, 1));
    result->tm_isdst = 0;
    return result;
}

struct tm *localtime_r(const time_t *timep, struct tm *result) {
    return gmtime_r(timep, result);
}

time_t mktime(struct tm *tm) {
    if (!tm) return -1;
    int y = tm->tm_year + 1900;
    int mon = tm->tm_mon;
    y += mon / 12;
    mon %= 12;
    if (mon < 0) {
        mon += 12;
        y--;
    }
    int64_t days =
        nsh_days_from_civil(y, (unsigned)mon + 1, (unsigned)tm->tm_mday);
    return (time_t)(days * 86400 + tm->tm_hour * 3600 + tm->tm_min * 60 +
                    tm->tm_sec);
}

double difftime(time_t a, time_t b) { return (double)a - (double)b; }

void tzset(void) {}

/* ---- mmap wrappers (arena-backed) ---------------------------------------- */

extern int __madvise(void *addr, size_t len, int advice);

void *mmap64(void *addr, size_t len, int prot, int flags, int fd, off_t off) {
    return mmap(addr, len, prot, flags, fd, off);
}
int madvise(void *addr, size_t len, int advice) {
    return __madvise(addr, len, advice);
}

/* ---- miscellaneous libc / newlib / unwind symbols ------------------------ */

void __assert_func(const char *file, int line, const char *func,
                   const char *expr) {
    char buf[192];
    snprintf(buf, sizeof(buf), "[nsh] assert failed: %s:%d %s: %s\n",
             file ? file : "?", line, func ? func : "?", expr ? expr : "?");
    oa_write(1, buf, strlen(buf));
    abort();
}

void *_impure_ptr = NULL;

int __xpg_strerror_r(int err, char *buf, size_t len) {
    if (!buf || len == 0) return ERANGE;
    const char *m = strerror(err);
    size_t n = strlen(m);
    if (n >= len) n = len - 1;
    memcpy(buf, m, n);
    buf[n] = 0;
    return 0;
}

int __cxa_guard_acquire(uint64_t *guard) {
    if (!guard) return 0;
    if (*guard & 1) return 0;
    return 1;
}
void __cxa_guard_release(uint64_t *guard) {
    if (guard) *guard |= 1;
}
void __cxa_guard_abort(uint64_t *guard) { (void)guard; }

void _Unwind_Resume(void *exc) { (void)exc; abort(); }
void _Unwind_DeleteException(void *exc) { (void)exc; }
void _Unwind_SetIP(void *ctx, uintptr_t ip) {
    (void)ctx;
    (void)ip;
}
void _Unwind_SetGR(void *ctx, int idx, uintptr_t val) {
    (void)ctx;
    (void)idx;
    (void)val;
}
uintptr_t _Unwind_GetIP(void *ctx) {
    (void)ctx;
    return 0;
}
uintptr_t _Unwind_GetIPInfo(void *ctx, int *ip_before_insn) {
    (void)ctx;
    if (ip_before_insn) *ip_before_insn = 0;
    return 0;
}
uintptr_t _Unwind_GetLanguageSpecificData(void *ctx) {
    (void)ctx;
    return 0;
}
uintptr_t _Unwind_GetRegionStart(void *ctx) {
    (void)ctx;
    return 0;
}
uintptr_t _Unwind_GetDataRelBase(void *ctx) {
    (void)ctx;
    return 0;
}
uintptr_t _Unwind_GetTextRelBase(void *ctx) {
    (void)ctx;
    return 0;
}
int _Unwind_Backtrace(int (*fn)(void *, void *), void *arg) {
    (void)fn;
    (void)arg;
    return 0;
}

/* Network / spawn / process stubs: the NSH runtime is offline and launches
 * apps in-process, but Rust std carries references to these symbols. */
#include <netdb.h>
#include <spawn.h>
#include <sys/epoll.h>
#include <sys/eventfd.h>
#include <sys/socket.h>

int socket(int domain, int type, int proto) {
    (void)domain;
    (void)type;
    (void)proto;
    errno = ENOSYS;
    return -1;
}
int socketpair(int domain, int type, int proto, int sv[2]) {
    (void)domain;
    (void)type;
    (void)proto;
    (void)sv;
    errno = ENOSYS;
    return -1;
}
int connect(int fd, const struct sockaddr *addr, socklen_t len) {
    (void)fd;
    (void)addr;
    (void)len;
    errno = ENOSYS;
    return -1;
}
ssize_t send(int fd, const void *buf, size_t len, int flags) {
    (void)fd;
    (void)buf;
    (void)len;
    (void)flags;
    errno = ENOSYS;
    return -1;
}
ssize_t recv(int fd, void *buf, size_t len, int flags) {
    (void)fd;
    (void)buf;
    (void)len;
    (void)flags;
    errno = ENOSYS;
    return -1;
}
ssize_t sendmsg(int fd, const struct msghdr *msg, int flags) {
    (void)fd;
    (void)msg;
    (void)flags;
    errno = ENOSYS;
    return -1;
}
ssize_t recvmsg(int fd, struct msghdr *msg, int flags) {
    (void)fd;
    (void)msg;
    (void)flags;
    errno = ENOSYS;
    return -1;
}
int shutdown(int fd, int how) {
    (void)fd;
    (void)how;
    errno = ENOSYS;
    return -1;
}
int getsockopt(int fd, int level, int name, void *val, socklen_t *len) {
    (void)fd;
    (void)level;
    (void)name;
    (void)val;
    (void)len;
    errno = ENOSYS;
    return -1;
}
int getaddrinfo(const char *node, const char *service,
                const struct addrinfo *hints, struct addrinfo **res) {
    (void)node;
    (void)service;
    (void)hints;
    (void)res;
    return EAI_FAIL;
}
void freeaddrinfo(struct addrinfo *res) { (void)res; }
const char *gai_strerror(int err) {
    (void)err;
    return "offline";
}
__attribute__((__weak__)) int eventfd(unsigned int initval, int flags) {
    (void)initval;
    (void)flags;
    errno = ENOSYS;
    return -1;
}
int posix_spawn_file_actions_init(posix_spawn_file_actions_t *fa) {
    (void)fa;
    return ENOSYS;
}
int posix_spawn_file_actions_destroy(posix_spawn_file_actions_t *fa) {
    (void)fa;
    return 0;
}
int posix_spawn_file_actions_adddup2(posix_spawn_file_actions_t *fa,
                                     int fd, int newfd) {
    (void)fa;
    (void)fd;
    (void)newfd;
    return ENOSYS;
}
int posix_spawn_file_actions_addchdir_np(posix_spawn_file_actions_t *fa,
                                         const char *path) {
    (void)fa;
    (void)path;
    return ENOSYS;
}
int posix_spawnattr_init(posix_spawnattr_t *attr) {
    (void)attr;
    return ENOSYS;
}
int posix_spawnattr_destroy(posix_spawnattr_t *attr) {
    (void)attr;
    return 0;
}
int posix_spawnattr_setflags(posix_spawnattr_t *attr, short flags) {
    (void)attr;
    (void)flags;
    return ENOSYS;
}
int posix_spawnattr_setpgroup(posix_spawnattr_t *attr, pid_t pgrp) {
    (void)attr;
    (void)pgrp;
    return ENOSYS;
}
int posix_spawnattr_setsigdefault(posix_spawnattr_t *attr,
                                  const sigset_t *set) {
    (void)attr;
    (void)set;
    return ENOSYS;
}
int posix_spawnp(pid_t *pid, const char *file,
                 const posix_spawn_file_actions_t *fa,
                 const posix_spawnattr_t *attr, char *const argv[],
                 char *const envp[]) {
    (void)pid;
    (void)file;
    (void)fa;
    (void)attr;
    (void)argv;
    (void)envp;
    return ENOSYS;
}
int execvp(const char *file, char *const argv[]) {
    (void)file;
    (void)argv;
    errno = ENOSYS;
    return -1;
}
int futimens(int fd, const struct timespec times[2]) {
    (void)fd;
    (void)times;
    return 0;
}
int chroot(const char *path) {
    (void)path;
    errno = ENOSYS;
    return -1;
}
int setuid(uid_t uid) {
    (void)uid;
    return 0;
}
int setgid(gid_t gid) {
    (void)gid;
    return 0;
}
int setgroups(size_t n, const gid_t *list) {
    (void)n;
    (void)list;
    return 0;
}
int pause(void) {
    for (;;) mk_sleep(1000);
}
int waitid(idtype_t idtype, id_t id, siginfo_t *infop, int options) {
    (void)idtype;
    (void)id;
    (void)infop;
    (void)options;
    errno = ECHILD;
    return -1;
}
void *dlsym(void *handle, const char *symbol) {
    (void)handle;
    (void)symbol;
    return NULL;
}
