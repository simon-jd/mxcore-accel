// SPDX-License-Identifier: GPL-2.0-only
/*
 * Guest-side tests for the mxcore-accel driver (static binary, built by scripts/build-guest-tests.sh).
 *
 * Usage: mxgemm_test TEST [ARG]. The tests, their arguments and what each one checks are listed once, in the
 * tests[] table at the end of this file; mxgemm_test without arguments prints that table. The wrappers
 * tests/guest/test_*.sh run one test each; scripts/test-guest-list.sh checks that the wrappers, tests/guest/list
 * and the table agree.
 *
 * A test prints its results on stdout as lines "<test>: ..." (scripts/summarize-run.sh collects them for
 * docs/results/runs.md) and exits 0. A failure prints "<test>: FAIL: ..." on stderr and exits 1.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "drm.h"
#include "mxcore_accel.h"

#define NODE "/dev/accel/accel0"
#define REGS "/sys/kernel/debug/mxcore/regs"

/* WAIT timeouts (drm_mxcore_wait.timeout_ns) */
#define MS_NS(ms) ((int64_t)(ms) * 1000 * 1000)
#define SEC_NS(s) ((int64_t)(s) * 1000 * 1000 * 1000)

#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))

static const char *test_name = "mxgemm_test";
static char **test_args;    /* the test's arguments (after its name) */

/* A forked child's die() exits with this, which no exit code a child uses for a job status can be. */
#define CHILD_DIE_EXIT 100
static int die_exit = 1;

__attribute__((noreturn, format(printf, 1, 2)))
static void die(const char *fmt, ...)
{
    va_list ap;
    fprintf(stderr, "%s: FAIL: ", test_name);
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
    exit(die_exit);
}

/* fork(); the child's failures exit with CHILD_DIE_EXIT. */
static pid_t fork_child(void)
{
    pid_t p = fork();
    if (p < 0)
        die("fork");
    if (!p)
        die_exit = CHILD_DIE_EXIT;
    return p;
}

/* ---- device access ---- */

struct mxcase {
    uint32_t m, n, k;
    uint8_t *a, *b;
    uint32_t *c;
    size_t a_len, b_len, c_len;
};

static void load_case(const char *name, struct mxcase *cs)
{
    char path[256];
    snprintf(path, sizeof(path), "/tests/cases/%s.bin", name);
    FILE *f = fopen(path, "rb");
    if (!f)
        die("open %s: %s", path, strerror(errno));
    char magic[4];
    uint32_t hdr[3];
    if (fread(magic, 1, 4, f) != 4 || memcmp(magic, "MXGC", 4) || fread(hdr, 4, 3, f) != 3)
        die("%s: bad header", path);
    cs->m = hdr[0];
    cs->n = hdr[1];
    cs->k = hdr[2];
    cs->a_len = (size_t)cs->m * cs->k;      /* m * k/32 slots * 32 bytes */
    cs->b_len = (size_t)cs->n * cs->k;
    cs->c_len = (size_t)cs->m * cs->n * 4;
    cs->a = malloc(cs->a_len);
    cs->b = malloc(cs->b_len);
    cs->c = malloc(cs->c_len);
    if (!cs->a || !cs->b || !cs->c)
        die("malloc");
    if (fread(cs->a, 1, cs->a_len, f) != cs->a_len || fread(cs->b, 1, cs->b_len, f) != cs->b_len ||
        fread(cs->c, 1, cs->c_len, f) != cs->c_len)
        die("%s: short file", path);
    fclose(f);
}

static int open_node(void)
{
    int fd = open(NODE, O_RDWR | O_CLOEXEC);
    if (fd < 0)
        die("open " NODE ": %s", strerror(errno));
    return fd;
}

struct bo {
    uint32_t handle;
    size_t size;
    void *map;
};

static struct bo bo_new(int fd, size_t size)
{
    struct drm_mxcore_bo_create cr = { .size = size };
    if (ioctl(fd, DRM_IOCTL_MXCORE_BO_CREATE, &cr))
        die("BO_CREATE %zu: %s", size, strerror(errno));
    struct drm_mxcore_bo_mmap_offset mo = { .handle = cr.handle };
    if (ioctl(fd, DRM_IOCTL_MXCORE_BO_MMAP_OFFSET, &mo))
        die("BO_MMAP_OFFSET: %s", strerror(errno));
    void *p = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, (off_t)mo.offset);
    if (p == MAP_FAILED)
        die("mmap: %s", strerror(errno));
    return (struct bo){ .handle = cr.handle, .size = size, .map = p };
}

static void bo_close(int fd, struct bo *b)
{
    if (b->map)
        munmap(b->map, b->size);
    b->map = NULL;
    struct drm_gem_close gc = { .handle = b->handle };
    if (ioctl(fd, DRM_IOCTL_GEM_CLOSE, &gc))
        die("GEM_CLOSE: %s", strerror(errno));
}

static int submit_raw(int fd, struct drm_mxcore_submit *s)
{
    return ioctl(fd, DRM_IOCTL_MXCORE_SUBMIT, s) ? -errno : 0;
}

static uint64_t submit(int fd, struct bo *a, struct bo *b, struct bo *c, uint32_t m, uint32_t n, uint32_t k)
{
    struct drm_mxcore_submit s = {
        .a_handle = a->handle, .b_handle = b->handle, .c_handle = c->handle,
        .m = m, .n = n, .k = k,
    };
    int r = submit_raw(fd, &s);
    if (r)
        die("SUBMIT %ux%ux%u: %s", m, n, k, strerror(-r));
    if (!s.seq)
        die("SUBMIT returned seq 0");
    return s.seq;
}

static int wait_seq(int fd, uint64_t seq, int64_t timeout_ns)
{
    struct drm_mxcore_wait w = { .seq = seq, .timeout_ns = timeout_ns };
    if (ioctl(fd, DRM_IOCTL_MXCORE_WAIT, &w))
        die("WAIT %" PRIu64 ": %s", seq, strerror(errno));
    return w.status;
}

static void check_c(const struct mxcase *cs, const uint32_t *got, const char *what)
{
    size_t bad = 0, first = 0;
    for (size_t i = 0; i < (size_t)cs->m * cs->n; i++) {
        if (got[i] != cs->c[i]) {
            if (!bad++)
                first = i;
        }
    }
    if (bad)
        die("%s: %zu/%u C mismatches, first [%zu][%zu] got 0x%08x want 0x%08x", what, bad, cs->m * cs->n,
            first / cs->n, first % cs->n, got[first], cs->c[first]);
}

/* Reads one register line ("NAME 0x...." or "name N") from debugfs. */
static uint64_t reg(const char *name)
{
    FILE *f = fopen(REGS, "r");
    char key[64];
    unsigned long long v;
    if (!f)
        die("open " REGS ": %s", strerror(errno));
    while (fscanf(f, "%63s %lli", key, &v) == 2) {
        if (!strcmp(key, name)) {
            fclose(f);
            return v;
        }
    }
    fclose(f);
    die("register %s not in " REGS, name);
    return 0;
}

static void hostctl(const char *req)
{
    char cmd[256];
    snprintf(cmd, sizeof(cmd), "/tests/hostctl %s >/dev/null", req);
    if (system(cmd))
        die("hostctl %s failed", req);
}

/* ---- helpers ---- */

static double now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1e3 + ts.tv_nsec / 1e6;
}

/* One GEMM's buffers: A and B filled from a case, nc C buffers (0xA5) to submit into. */
#define GEMM_MAX_C 16
struct gemm {
    const struct mxcase *cs;
    struct bo a, b, c[GEMM_MAX_C];
    int nc;
};

/* Adds one C buffer, filled with 0xA5; returns its index. */
static int gemm_add_c(int fd, struct gemm *g)
{
    if (g->nc == GEMM_MAX_C)
        die("more than %d C buffers", GEMM_MAX_C);
    g->c[g->nc] = bo_new(fd, g->cs->c_len);
    memset(g->c[g->nc].map, 0xA5, g->cs->c_len);
    return g->nc++;
}

static void gemm_new(int fd, const struct mxcase *cs, int nc, struct gemm *g)
{
    g->cs = cs;
    g->nc = 0;
    g->a = bo_new(fd, cs->a_len);
    g->b = bo_new(fd, cs->b_len);
    memcpy(g->a.map, cs->a, cs->a_len);
    memcpy(g->b.map, cs->b, cs->b_len);
    while (g->nc < nc)
        gemm_add_c(fd, g);
}

static uint64_t gemm_submit(int fd, struct gemm *g, int i)
{
    return submit(fd, &g->a, &g->b, &g->c[i], g->cs->m, g->cs->n, g->cs->k);
}

static void gemm_close(int fd, struct gemm *g)
{
    bo_close(fd, &g->a);
    bo_close(fd, &g->b);
    for (int i = 0; i < g->nc; i++)
        bo_close(fd, &g->c[i]);
}

/* Poll a debugfs counter until it reaches @want or @ms pass; returns its last value. */
static uint64_t reg_wait(const char *name, uint64_t want, int ms)
{
    uint64_t v = reg(name);
    for (int i = 0; i < ms / 10 && v != want; i++) {
        usleep(10000);
        v = reg(name);
    }
    return v;
}

/* Every job and buffer is gone once nothing is queued: the end state each fault test must reach. */
static void expect_quiescent(const char *what, uint64_t bos0)
{
    uint64_t jobs = reg_wait("jobs", 0, 5000), bos = reg_wait("bos", bos0, 5000);
    uint64_t inflight = reg("inflight");
    if (jobs || inflight || bos != bos0)
        die("%s: not quiescent: jobs %" PRIu64 " inflight %" PRIu64 " bos %" PRIu64 " (want 0/0/%" PRIu64 ")",
            what, jobs, inflight, bos, bos0);
}

/* ---- functional tests ---- */

static void run_one(int fd, const char *name)
{
    struct mxcase cs;
    struct gemm g;
    load_case(name, &cs);
    gemm_new(fd, &cs, 1, &g);
    uint64_t ext0 = reg("extensions"), resets0 = reg("resets");
    double t0 = now_ms();
    uint64_t seq = gemm_submit(fd, &g, 0);
    /* 60 s: the RTL backend needs 9-11 s for the max case (the driver extends its timeout while PROGRESS moves) */
    int st = wait_seq(fd, seq, SEC_NS(60));
    double dt = now_ms() - t0;
    if (st)
        die("%s: wait status %d", name, st);
    check_c(&cs, g.c[0].map, name);
    printf("%s: %ux%ux%u seq %" PRIu64 " bit-exact, %.1f ms submit to done, backend %s, "
           "timeout extensions +%" PRIu64 ", resets +%" PRIu64 "\n", name, cs.m, cs.n, cs.k, seq, dt,
           reg("BACKEND") ? "rtl" : "c", reg("extensions") - ext0, reg("resets") - resets0);
    /* A slow job that keeps making progress (backend=rtl, max) must be extended, never reset. */
    if (reg("resets") != resets0)
        die("%s: the device was reset while computing a healthy job", name);
    gemm_close(fd, &g);
}

/* small, max: the test's name is the case's name */
static void test_case(void)
{
    int fd = open_node();
    run_one(fd, test_name);
    close(fd);
}

#define MP_PROCS 4
#define MP_JOBS 16

static void multi_child(int id)
{
    char name[16];
    snprintf(name, sizeof(name), "mp%d", id);
    int fd = open_node();
    struct mxcase cs;
    struct gemm g;
    uint64_t seq[MP_JOBS];
    load_case(name, &cs);
    gemm_new(fd, &cs, 0, &g);
    for (int j = 0; j < MP_JOBS; j++) {
        gemm_add_c(fd, &g);     /* allocated one by one between the submits, so jobs start while we queue */
        seq[j] = gemm_submit(fd, &g, j);
        if (j && seq[j] <= seq[j - 1])
            die("%s: seq not increasing (%" PRIu64 " after %" PRIu64 ")", name, seq[j], seq[j - 1]);
    }
    for (int j = MP_JOBS - 1; j >= 0; j--) {   /* wait out of order on purpose */
        int st = wait_seq(fd, seq[j], SEC_NS(30));
        if (st)
            die("%s job %d: status %d", name, j, st);
    }
    for (int j = 0; j < MP_JOBS; j++)
        check_c(&cs, g.c[j].map, name);
    gemm_close(fd, &g);
    close(fd);
    exit(0);
}

static void test_multi(void)
{
    uint64_t done0 = reg("DONE_SEQ_LO");
    pid_t pids[MP_PROCS];
    for (int i = 0; i < MP_PROCS; i++) {
        pids[i] = fork_child();
        if (!pids[i])
            multi_child(i);
    }
    int failed = 0;
    for (int i = 0; i < MP_PROCS; i++) {
        int ws;
        if (waitpid(pids[i], &ws, 0) < 0 || !WIFEXITED(ws) || WEXITSTATUS(ws))
            failed++;
    }
    if (failed)
        die("%d of %d processes failed", failed, MP_PROCS);
    uint64_t done1 = reg("DONE_SEQ_LO");
    if (done1 - done0 != MP_PROCS * MP_JOBS)
        die("device completed %" PRIu64 " descriptors, want %d", done1 - done0, MP_PROCS * MP_JOBS);
    printf("multi: %d processes x %d jobs ok, completed seq %" PRIu64 " -> %" PRIu64 "\n", MP_PROCS, MP_JOBS,
           done0, done1);
}

/*
 * threads: several threads SUBMIT and WAIT on one fd at once, with jobs queued up behind x-fault-delay-ms, so
 * that their SUBMITs prune the file's fence table concurrently (RR-C3). A regression net for a narrow race: it
 * cannot force it, but KASAN reports it if it hits.
 */
#define TH_THREADS 4
#define TH_SECONDS 10

struct th_worker {
    pthread_t tid;
    int fd;
    const struct mxcase *cs;
    uint64_t jobs;
};

static void *threads_worker(void *arg)
{
    struct th_worker *w = arg;
    struct gemm g;
    uint64_t seq[GEMM_MAX_C];
    gemm_new(w->fd, w->cs, GEMM_MAX_C, &g);    /* this thread's own C buffers */
    double end = now_ms() + TH_SECONDS * 1e3;
    while (now_ms() < end) {
        for (int i = 0; i < GEMM_MAX_C; i++) {
            memset(g.c[i].map, 0xA5, w->cs->c_len);
            seq[i] = gemm_submit(w->fd, &g, i);
            int st = i % 4 == 3 ? wait_seq(w->fd, seq[i], SEC_NS(10)) : 0;
            if (st)
                die("job seq %" PRIu64 ": status %d", seq[i], st);
        }
        for (int i = 0; i < GEMM_MAX_C; i++) {
            int st = wait_seq(w->fd, seq[i], SEC_NS(10));
            if (st)
                die("job seq %" PRIu64 ": status %d", seq[i], st);
            check_c(w->cs, g.c[i].map, "threads");
        }
        w->jobs += GEMM_MAX_C;
    }
    gemm_close(w->fd, &g);
    return NULL;
}

static void test_threads(void)
{
    struct mxcase cs;
    struct th_worker w[TH_THREADS];
    load_case("small", &cs);
    uint64_t bos0 = reg("bos"), done0 = reg("DONE_SEQ_LO"), jobs = 0;
    int fd = open_node();
    alarm(TH_SECONDS + 60);     /* a hang kills us with SIGALRM */

    hostctl("qom-set x-fault-delay-ms 2");     /* each job holds the device 2 ms: the submits queue up */
    for (int i = 0; i < TH_THREADS; i++) {
        w[i] = (struct th_worker){ .fd = fd, .cs = &cs };
        int r = pthread_create(&w[i].tid, NULL, threads_worker, &w[i]);
        if (r)
            die("pthread_create: %s", strerror(r));
    }
    for (int i = 0; i < TH_THREADS; i++) {
        pthread_join(w[i].tid, NULL);
        jobs += w[i].jobs;
    }
    hostctl("qom-set x-fault-delay-ms 0");
    close(fd);
    expect_quiescent("threads", bos0);
    uint64_t done1 = reg("DONE_SEQ_LO");
    if (done1 - done0 != jobs)
        die("device completed %" PRIu64 " descriptors, want %" PRIu64, done1 - done0, jobs);
    printf("threads: %d threads on one fd for %d s, %" PRIu64 " jobs ok and bit-exact, completed seq %" PRIu64
           " -> %" PRIu64 "\n", TH_THREADS, TH_SECONDS, jobs, done0, done1);
}

static void test_bad(void)
{
    int fd = open_node();
    /* BOs are page-sized (sizes round up to 4 KiB); a 4 x 4 x 64 job needs A/B 256 bytes, C 64 bytes. */
    struct bo a = bo_new(fd, 4096), b = bo_new(fd, 4096), c = bo_new(fd, 4096);
    const struct drm_mxcore_submit good = {
        .a_handle = a.handle, .b_handle = b.handle, .c_handle = c.handle, .m = 4, .n = 4, .k = 64,
    };
    struct {
        const char *what;
        struct drm_mxcore_submit s;
        int want;
    } cases[32];
    int nc = 0;
#define BAD(desc, field, val, err) do { \
        cases[nc].what = desc; cases[nc].s = good; cases[nc].s.field = (val); cases[nc].want = (err); nc++; \
    } while (0)
    BAD("k=48 (k%32)", k, 48, -EINVAL);
    BAD("k=0", k, 0, -EINVAL);
    BAD("k=4128 (>4096)", k, 4128, -EINVAL);
    BAD("m=0", m, 0, -EINVAL);
    BAD("m=257", m, 257, -EINVAL);
    BAD("n=0", n, 0, -EINVAL);
    BAD("n=257", n, 257, -EINVAL);
    BAD("flags=1", flags, 1, -EINVAL);
    BAD("pad=1", pad, 1, -EINVAL);
    BAD("a_offset past BO", a_offset, 4096, -EINVAL);
    BAD("a_offset 3872 (A overruns BO by 32)", a_offset, 4096 - 256 + 32, -EINVAL);
    BAD("b_offset overflow", b_offset, UINT64_MAX - 31, -EINVAL);
    BAD("c_offset 4036 (C overruns BO by 4)", c_offset, 4096 - 64 + 4, -EINVAL);
    BAD("c_offset misaligned", c_offset, 2, -EINVAL);
    BAD("a_offset misaligned", a_offset, 16, -EINVAL);
    BAD("m=128 (A overruns)", m, 128, -EINVAL);
    BAD("k=4096 (A overruns)", k, 4096, -EINVAL);
    BAD("bad a_handle", a_handle, 9999, -ENOENT);
    BAD("bad c_handle", c_handle, 0, -ENOENT);

    uint64_t tail0 = reg("RING_TAIL"), done0 = reg("DONE_SEQ_LO");
    memset(c.map, 0x5A, 64);
    for (int i = 0; i < nc; i++) {
        int r = submit_raw(fd, &cases[i].s);
        if (r != cases[i].want)
            die("%s: got %d (%s), want %d", cases[i].what, r, strerror(-r), cases[i].want);
    }
    if (reg("RING_TAIL") != tail0 || reg("DONE_SEQ_LO") != done0 || reg("ERROR_CODE"))
        die("device saw activity from rejected submits");
    for (int i = 0; i < 64; i++)
        if (((uint8_t *)c.map)[i] != 0x5A)
            die("C written by a rejected submit");
    struct drm_mxcore_wait w = { .seq = UINT64_MAX / 2, .timeout_ns = 0 };
    if (!ioctl(fd, DRM_IOCTL_MXCORE_WAIT, &w) || errno != EINVAL)
        die("WAIT on a seq never issued: want EINVAL");
    struct drm_mxcore_bo_create cr = { .size = 0 };
    if (!ioctl(fd, DRM_IOCTL_MXCORE_BO_CREATE, &cr) || errno != EINVAL)
        die("BO_CREATE size 0: want EINVAL");
    cr.size = 1ULL << 40;
    if (!ioctl(fd, DRM_IOCTL_MXCORE_BO_CREATE, &cr) || errno != EINVAL)
        die("BO_CREATE 1 TiB: want EINVAL");

    /* The device still works afterwards. */
    struct drm_mxcore_submit s = good;
    if (submit_raw(fd, &s) || wait_seq(fd, s.seq, SEC_NS(5)))
        die("good submit after bad ones failed");
    printf("bad: %d invalid submits rejected, device untouched\n", nc);
    bo_close(fd, &a);
    bo_close(fd, &b);
    bo_close(fd, &c);
    close(fd);
}

static void test_close_queued(void)
{
    int fd = open_node();
    struct mxcase cs;
    struct gemm g;
    load_case("small", &cs);
    uint64_t bos0 = reg("bos");
    gemm_new(fd, &cs, 1, &g);
    hostctl("qom-set x-fault-stall true");
    uint64_t seq = gemm_submit(fd, &g, 0);
    gemm_close(fd, &g);
    if (reg("bos") != bos0 + 3)
        die("BOs freed while their job is queued (bos %" PRIu64 ", want %" PRIu64 ")", reg("bos"), bos0 + 3);
    hostctl("qom-set x-fault-stall false");
    int st = wait_seq(fd, seq, SEC_NS(5));
    if (st)
        die("wait status %d", st);
    for (int i = 0; i < 100 && reg("bos") != bos0; i++)
        usleep(10000);
    if (reg("bos") != bos0)
        die("BOs not freed after completion (bos %" PRIu64 ", want %" PRIu64 ")", reg("bos"), bos0);
    printf("close_queued: job completed after handles closed, BOs freed\n");
    close(fd);
}

static void test_wait_timeout(void)
{
    int fd = open_node();
    struct mxcase cs;
    struct gemm g;
    load_case("small", &cs);
    gemm_new(fd, &cs, 1, &g);
    hostctl("qom-set x-fault-stall true");
    uint64_t seq = gemm_submit(fd, &g, 0);
    int st = wait_seq(fd, seq, MS_NS(10));
    if (st != -ETIMEDOUT)
        die("stalled WAIT 10 ms: status %d, want %d", st, -ETIMEDOUT);
    st = wait_seq(fd, seq, 0);
    if (st != -ETIMEDOUT)
        die("stalled WAIT poll: status %d, want %d", st, -ETIMEDOUT);
    hostctl("qom-set x-fault-stall false");
    st = wait_seq(fd, seq, SEC_NS(5));
    if (st)
        die("WAIT after clearing the stall: status %d", st);
    check_c(&cs, g.c[0].map, "wait_timeout");
    printf("wait_timeout: -ETIMEDOUT while stalled, completed after\n");
    gemm_close(fd, &g);
    close(fd);
}

/* ---- fault tests ---- */

static void test_lost_irq(void)
{
    int fd = open_node();
    struct mxcase cs;
    struct gemm g;
    load_case("small", &cs);
    gemm_new(fd, &cs, 5, &g);
    uint64_t lost0 = reg("lost_irqs"), resets0 = reg("resets");

    hostctl("qom-set x-fault-drop-irq true");
    double t0 = now_ms();
    uint64_t seq = gemm_submit(fd, &g, 0);
    int st = wait_seq(fd, seq, SEC_NS(3));
    double dt = now_ms() - t0;
    hostctl("qom-set x-fault-drop-irq false");
    if (st)
        die("job with a dropped IRQ: status %d, want 0 (the device did finish it)", st);
    if (dt < 300 || dt > 2000)
        die("job with a dropped IRQ finished after %.0f ms, want about job_timeout_ms (500)", dt);
    check_c(&cs, g.c[0].map, "lost_irq");
    if (reg("lost_irqs") != lost0 + 1 || reg("resets") != resets0)
        die("lost_irqs %" PRIu64 " resets %" PRIu64 ", want %" PRIu64 " and %" PRIu64, reg("lost_irqs"),
            reg("resets"), lost0 + 1, resets0);

    t0 = now_ms();
    uint64_t seqs[4];
    for (int i = 0; i < 4; i++)
        seqs[i] = gemm_submit(fd, &g, i + 1);
    for (int i = 0; i < 4; i++)
        if ((st = wait_seq(fd, seqs[i], SEC_NS(3))))
            die("job after recovery: status %d", st);
    double dt2 = now_ms() - t0;
    if (dt2 > 250)
        die("4 jobs after recovery took %.0f ms; IRQs not back?", dt2);
    for (int i = 1; i < 5; i++)
        check_c(&cs, g.c[i].map, "lost_irq after");
    printf("lost_irq: recovered after %.0f ms without a reset, next 4 jobs in %.0f ms\n", dt, dt2);
    gemm_close(fd, &g);
    close(fd);
}

/*
 * Child: one job, wait forever; the exit code encodes the status (0 ok, 1 -EIO, 2 -ETIMEDOUT, 10 any other).
 * A failed check (a wait over 2 s, a wrong C) exits CHILD_DIE_EXIT, which the parent cannot count as a status.
 */
static void reset_waiter(const struct mxcase *cs)
{
    int fd = open_node();
    struct gemm g;
    alarm(10);      /* a hang kills us with SIGALRM, which the parent reports */
    gemm_new(fd, cs, 1, &g);
    double t0 = now_ms();
    uint64_t seq = gemm_submit(fd, &g, 0);
    int st = wait_seq(fd, seq, -1);
    double dt = now_ms() - t0;
    if (dt > 2000)
        die("waited %.0f ms (status %d), limit 2000", dt, st);
    if (st == 0)
        check_c(cs, g.c[0].map, "reset_waiting");
    printf("reset_waiting: pid %d status %d after %.0f ms\n", getpid(), st, dt);
    gemm_close(fd, &g);
    close(fd);
    exit(st == 0 ? 0 : st == -EIO ? 1 : st == -ETIMEDOUT ? 2 : 10);
}

static void test_reset_waiting(void)
{
    struct mxcase cs;
    load_case("small", &cs);
    uint64_t bos0 = reg("bos"), resets0 = reg("resets");

    hostctl("qom-set x-fault-stall true");
    pid_t pids[2];
    for (int i = 0; i < 2; i++) {
        if (!(pids[i] = fork_child()))
            reset_waiter(&cs);
    }
    /*
     * The stall holds the first job's completion, so nothing leaves the ring before the reset. Both jobs must be on
     * it before the reset comes: only then is the second one an innocent job the reset has to replay.
     */
    uint64_t on_ring = reg("inflight");
    for (int i = 0; i < 300 && on_ring < 2 && reg("resets") == resets0; i++) {
        usleep(5000);
        on_ring = reg("inflight");
    }
    if (on_ring < 2) {
        hostctl("qom-set x-fault-stall false");
        die("the two jobs were not on the ring together before the reset (inflight %" PRIu64 ", resets +%" PRIu64
            "): nothing to replay", on_ring, reg("resets") - resets0);
    }
    /* The stalled job times out and the device is reset; un-stall so the replayed job can finish. */
    uint64_t r = reg_wait("resets", resets0 + 1, 3000);
    hostctl("qom-set x-fault-stall false");
    if (r < resets0 + 1)
        die("no reset within 3 s of a stall (resets %" PRIu64 ")", r);

    int ok = 0, timedout = 0, eio = 0;
    for (int i = 0; i < 2; i++) {
        int ws;
        if (waitpid(pids[i], &ws, 0) < 0 || !WIFEXITED(ws))
            die("waiter %d did not exit normally (hung or crashed)", i);
        switch (WEXITSTATUS(ws)) {
        case 0: ok++; break;
        case 1: eio++; break;
        case 2: timedout++; break;
        case CHILD_DIE_EXIT: die("waiter %d failed (its FAIL line is above)", i);
        default: die("waiter %d: unexpected exit %d", i, WEXITSTATUS(ws));
        }
    }
    /*
     * The reset job fails with -EIO (lost), never -ETIMEDOUT, which the uapi reserves for "not finished yet"; the
     * innocent one queued behind it is replayed and must complete, correct, in time.
     */
    if (ok != 1 || eio != 1)
        die("want 1 ok (replayed) and 1 -EIO (reset), got %d ok, %d -ETIMEDOUT, %d -EIO", ok, timedout, eio);
    expect_quiescent("reset_waiting", bos0);
    printf("reset_waiting: %d ok, %d -ETIMEDOUT, %d -EIO, resets %" PRIu64 " -> %" PRIu64 ", both jobs on the ring "
           "before the reset\n", ok, timedout, eio, resets0, reg("resets"));
}

/*
 * A job the device has already started stalls (its completion is held). The reset must come about one
 * job_timeout_ms (500) after the device stopped making progress, not two.
 *
 * Two small jobs (mp3) are queued back to back with x-fault-delay-ms 300, so each holds the device for 300 ms of
 * modelled time after its compute. The device starts the second job only when the first completes, i.e. after the
 * driver ran it: PROGRESS moves after run_job, as it does for any queued job and for every job with backend=rtl.
 * The stall is set while the second job is computed but not complete. (A single job with backend=c computes inline
 * in the doorbell write, before run_job reads PROGRESS, so it cannot show the problem.)
 * Time is measured from the later of PROGRESS's last observed change and the stall taking effect.
 */
static void test_stall_inflight(void)
{
    int fd = open_node();
    struct mxcase cs;
    struct gemm g;
    load_case("mp3", &cs);
    uint64_t bos0 = reg("bos"), resets0 = reg("resets"), ext0 = reg("extensions");
    gemm_new(fd, &cs, 2, &g);
    alarm(60);

    hostctl("qom-set x-fault-delay-ms 300");
    double t0 = now_ms();
    uint64_t first = gemm_submit(fd, &g, 0);
    uint64_t seq = gemm_submit(fd, &g, 1);
    if (wait_seq(fd, first, SEC_NS(5)))
        die("first job did not complete");
    double t_moved = now_ms();
    uint64_t p = reg("PROGRESS");
    hostctl("qom-set x-fault-stall true");
    double t_stall = now_ms();
    if (wait_seq(fd, seq, 0) == 0) {
        hostctl("qom-set x-fault-stall false");
        hostctl("qom-set x-fault-delay-ms 0");
        die("job finished before the stall took effect (%.0f ms after submit)", t_stall - t0);
    }

    double t_reset = 0, t_ext = 0;
    p = reg("PROGRESS");
    uint64_t ext = ext0;
    while (now_ms() - t0 < 40000) {
        uint64_t q = reg("PROGRESS"), e = reg("extensions");
        if (q != p) {
            p = q;
            t_moved = now_ms();
        }
        if (e != ext) {
            ext = e;
            t_ext = now_ms();
        }
        if (reg("resets") != resets0) {
            t_reset = now_ms();
            break;
        }
        usleep(2000);
    }
    hostctl("qom-set x-fault-stall false");
    hostctl("qom-set x-fault-delay-ms 0");
    if (!t_reset)
        die("no reset within 40 s of stalling a started job");
    int st = wait_seq(fd, seq, SEC_NS(5));
    if (st != -EIO)
        die("stalled job: status %d, want -EIO (%d)", st, -EIO);
    /* Later finite WAITs report the failure too, not "not finished yet" (-ETIMEDOUT), so a poll loop ends. */
    st = wait_seq(fd, seq, MS_NS(10));
    if (st != -EIO)
        die("stalled job, WAIT 10 ms after the reset: status %d, want -EIO (%d)", st, -EIO);
    double t_stop = t_moved > t_stall ? t_moved : t_stall;
    double lag = t_reset - t_stop;
    printf("stall_inflight: stall set %.0f ms after submit, PROGRESS last moved at %.0f ms, reset at %.0f ms: "
           "%.0f ms after the device stopped (job_timeout_ms 500), extensions +%" PRIu64 ", backend %s\n",
           t_stall - t0, t_moved - t0, t_reset - t0, lag, ext - ext0, reg("BACKEND") ? "rtl" : "c");
    fflush(stdout);
    if (t_ext && t_ext - t_stop > 100)
        die("timeout extension granted at %.0f ms, %.0f ms after the device stopped making progress", t_ext - t0,
            t_ext - t_stop);
    /* One period (500) + the driver's progress probe (200) + slack; two periods would be at least 1200. */
    if (lag > 950)
        die("reset came %.0f ms after the device stopped making progress, want at most one period (500) + "
            "probe (200) + 250", lag);
    gemm_close(fd, &g);
    close(fd);
    expect_quiescent("stall_inflight", bos0);
}

/*
 * A healthy device that makes no progress for a short while right at the timeout (as a backend thread does when
 * the host deschedules it) must not be reset. x-fault-delay-ms 600 adds 600 ms of modelled time after the compute,
 * during which PROGRESS does not move; the timeout (500 ms) fires about 100 ms before the job finishes. The driver's
 * progress probe must see the job finish instead of resetting it.
 */
static void test_pause_at_timeout(void)
{
    int fd = open_node();
    struct mxcase cs;
    struct gemm g;
    load_case("small", &cs);
    uint64_t bos0 = reg("bos"), resets0 = reg("resets"), timeouts0 = reg("timeouts");
    uint64_t calls0 = reg("timeout_calls"), probe_done0 = reg("probe_finished");
    gemm_new(fd, &cs, 1, &g);
    alarm(30);

    hostctl("qom-set x-fault-delay-ms 600");
    double t0 = now_ms();
    uint64_t seq = gemm_submit(fd, &g, 0);
    int st = wait_seq(fd, seq, SEC_NS(5));
    double dt = now_ms() - t0;
    hostctl("qom-set x-fault-delay-ms 0");
    uint64_t resets = reg("resets") - resets0, timeouts = reg("timeouts") - timeouts0;
    uint64_t calls = reg("timeout_calls") - calls0, probe_done = reg("probe_finished") - probe_done0;
    printf("pause_at_timeout: job paused 600 ms (job_timeout_ms 500) finished after %.0f ms, status %d, "
           "timeout handler +%" PRIu64 ", finished during probe +%" PRIu64 ", timeouts +%" PRIu64
           ", resets +%" PRIu64 "\n", dt, st, calls, probe_done, timeouts, resets);
    fflush(stdout);
    if (st || resets)
        die("pause_at_timeout: a job that finished ~100 ms after its timeout was reset (status %d, resets +%" PRIu64
            ")", st, resets);
    if (dt < 550)
        die("pause_at_timeout: finished after %.0f ms, before the 500 ms timeout plus a margin: nothing tested", dt);
    /* The pass must come from the probe, not from a timeout that never fired. */
    if (calls != 1 || probe_done != 1)
        die("pause_at_timeout: timeout work ran late or was cancelled (handler calls %" PRIu64
            ", finished during probe %" PRIu64 ")", calls, probe_done);
    check_c(&cs, g.c[0].map, "pause_at_timeout");
    gemm_close(fd, &g);
    close(fd);
    expect_quiescent("pause_at_timeout", bos0);
}

#define KILL_JOBS 8

static void kill_victim(const struct mxcase *cs, int ready_fd)
{
    int fd = open_node();
    struct gemm g;
    gemm_new(fd, cs, KILL_JOBS, &g);
    for (int i = 0; i < KILL_JOBS; i++)
        gemm_submit(fd, &g, i);
    if (write(ready_fd, "x", 1) != 1)
        die("pipe write");
    for (;;)
        pause();
}

static void kill_bystander(const struct mxcase *cs)
{
    int fd = open_node();
    struct gemm g;
    uint64_t seq[4];
    gemm_new(fd, cs, 4, &g);
    for (int i = 0; i < 4; i++)
        seq[i] = gemm_submit(fd, &g, i);
    for (int i = 0; i < 4; i++) {
        int st = wait_seq(fd, seq[i], SEC_NS(10));
        if (st)
            die("bystander job %d: status %d", i, st);
        check_c(cs, g.c[i].map, "bystander");
    }
    gemm_close(fd, &g);
    close(fd);
    exit(0);
}

static uint64_t done_seq(void)
{
    return reg("DONE_SEQ_HI") << 32 | reg("DONE_SEQ_LO");
}

static void test_kill_inflight(void)
{
    struct mxcase cs;
    load_case("small", &cs);
    uint64_t bos0 = reg("bos"), done0 = done_seq(), resets0 = reg("resets");
    int p[2];
    char c;

    hostctl("qom-set x-fault-delay-ms 100");    /* 8 jobs keep the device busy for ~800 ms */
    if (pipe(p))
        die("pipe");
    pid_t victim = fork_child();
    if (!victim)
        kill_victim(&cs, p[1]);
    if (read(p[0], &c, 1) != 1)
        die("victim did not get its jobs queued");
    /* Queued is not enough: the kill must find the victim's jobs on the ring (the scheduler pushes them later). */
    uint64_t inflight = reg("inflight");
    for (int i = 0; i < 200 && inflight < KILL_JOBS / 2; i++) {
        usleep(10000);
        inflight = reg("inflight");
    }
    if (inflight < KILL_JOBS / 2) {
        kill(victim, SIGKILL);
        die("victim's jobs never reached the ring (inflight %" PRIu64 " after 2 s, want >= %d)", inflight,
            KILL_JOBS / 2);
    }
    /* Only the victim has submitted so far: every seq up to hw_seq is one of its jobs. */
    uint64_t victim_last = reg("hw_seq");
    int go[2];
    if (pipe(go))
        die("pipe");
    /* The bystander waits until the checks right after the kill are done, so they see only the victim's jobs. */
    pid_t by = fork_child();
    if (!by) {
        close(go[1]);
        if (read(go[0], &c, 1) != 1)
            die("bystander: no go");
        kill_bystander(&cs);
    }
    close(go[0]);
    kill(victim, SIGKILL);
    int ws;
    if (waitpid(victim, &ws, 0) < 0 || !WIFSIGNALED(ws))
        die("victim not killed");
    /*
     * The victim has exited, and its exit released its file before waitpid returned. Its jobs the device has not
     * finished (seqs above COMPLETED_SEQ, up to victim_last) are on the ring without their process: the path under
     * test. The driver must still hold each of them (on its ring list, as a job object, with its C buffer and the
     * shared A and B) until it completes on the device with no reset. The driver's counters are read before
     * COMPLETED_SEQ, so a completion in between only loosens the bound.
     */
    uint64_t ring_exit = reg("inflight"), jobs_exit = reg("jobs"), bos_exit = reg("bos");
    uint64_t done_exit = done_seq();
    if (done_exit >= victim_last)
        die("every victim job finished before the victim exited (COMPLETED_SEQ %" PRIu64 ", victim's last seq %"
            PRIu64 "): the kill found no job on the ring", done_exit, victim_last);
    uint64_t left = victim_last - done_exit;
    if (ring_exit < left || jobs_exit < left || bos_exit < bos0 + 2 + left)
        die("the driver let go of the victim's %" PRIu64 " unfinished jobs (inflight %" PRIu64 ", jobs %" PRIu64
            ", bos +%" PRIu64 "; want >= %" PRIu64 ", >= %" PRIu64 ", >= +%" PRIu64 ")", left, ring_exit, jobs_exit,
            bos_exit - bos0, left, left, 2 + left);
    if (write(go[1], "x", 1) != 1)
        die("pipe write");
    close(go[1]);
    if (waitpid(by, &ws, 0) < 0 || !WIFEXITED(ws) || WEXITSTATUS(ws))
        die("bystander failed after the kill");
    hostctl("qom-set x-fault-delay-ms 0");
    expect_quiescent("kill_inflight", bos0);
    uint64_t done_end = done_seq(), resets = reg("resets") - resets0;
    if (done_end < victim_last || resets)
        die("the victim's jobs on the ring did not complete on the device (COMPLETED_SEQ %" PRIu64 ", want >= %"
            PRIu64 "; resets +%" PRIu64 ")", done_end, victim_last, resets);
    printf("kill_inflight: killed with %" PRIu64 " jobs on the ring (still held by the driver after the victim "
           "exited, then completed; %" PRIu64 " seen before the kill), bystander ok, device completed %" PRIu64
           " descriptors, everything freed\n", left, inflight, done_end - done0);
}

/* stress: workers submit random GEMMs; the parent kills/respawns them and toggles faults. */
#define ST_WORKERS 4
#define ST_CASES 5
#define MAX_C 8 /* jobs per worker batch: 1 + rand % MAX_C (changing it changes the seeded schedule) */
#define ST_LONG_STALL_US 1000000 /* job_timeout_ms (500) + MXCORE_PROGRESS_PROBE_MS (200) + 300 ms host slack */
static const char *st_case_names[ST_CASES] = { "small", "mp0", "mp1", "mp2", "mp3" };
static struct mxcase st_cases[ST_CASES];

struct st_stats {
    uint64_t ok, eio, etimedout, abandoned;
};

static void stress_worker(unsigned seed, struct st_stats *st)
{
    int fd = open_node();
    for (;;) {
        alarm(20);  /* a hang kills us with SIGALRM, which the parent reports */
        const struct mxcase *cs = &st_cases[rand_r(&seed) % ST_CASES];
        int nj = 1 + rand_r(&seed) % MAX_C;
        struct gemm g;
        uint64_t seq[MAX_C];
        gemm_new(fd, cs, nj, &g);
        for (int i = 0; i < nj; i++)
            seq[i] = gemm_submit(fd, &g, i);
        if (rand_r(&seed) % 8 == 0) {
            /* Walk away: close every handle and the file with the jobs still queued. */
            gemm_close(fd, &g);
            close(fd);
            __atomic_add_fetch(&st->abandoned, nj, __ATOMIC_RELAXED);
            fd = open_node();
            continue;
        }
        for (int i = 0; i < nj; i++) {
            int s = wait_seq(fd, seq[i], -1);
            if (s == 0) {
                check_c(cs, g.c[i].map, "stress");
                __atomic_add_fetch(&st->ok, 1, __ATOMIC_RELAXED);
            } else if (s == -EIO) {
                __atomic_add_fetch(&st->eio, 1, __ATOMIC_RELAXED);
            } else if (s == -ETIMEDOUT) {
                __atomic_add_fetch(&st->etimedout, 1, __ATOMIC_RELAXED);
            } else {
                die("stress: unexpected job status %d", s);
            }
        }
        gemm_close(fd, &g);
    }
}

static pid_t stress_spawn(unsigned seed, struct st_stats *st)
{
    pid_t p = fork_child();
    if (!p)
        stress_worker(seed, st);
    return p;
}

/* Reap a worker the parent killed; anything else (assertion failure, SIGALRM hang) fails the test. */
static void stress_reap(pid_t p)
{
    int ws;
    if (waitpid(p, &ws, 0) < 0)
        die("waitpid");
    if (!(WIFSIGNALED(ws) && WTERMSIG(ws) == SIGKILL))
        die("worker %d ended on its own (exit %d, signal %d)", p, WIFEXITED(ws) ? WEXITSTATUS(ws) : -1,
            WIFSIGNALED(ws) ? WTERMSIG(ws) : 0);
}

static void test_stress(void)
{
    int seconds = atoi(test_args[0]);
    for (int i = 0; i < ST_CASES; i++)
        load_case(st_case_names[i], &st_cases[i]);
    struct st_stats *st = mmap(NULL, sizeof(*st), PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    if (st == MAP_FAILED)
        die("mmap");
    memset(st, 0, sizeof(*st));
    uint64_t bos0 = reg("bos"), resets0 = reg("resets"), lost0 = reg("lost_irqs");
    unsigned seed = 12345;
    pid_t w[ST_WORKERS];
    int kills = 0, stalls = 0, long_stalls = 0, long_with_job = 0, long_paired = 0, drops = 0, delays = 0;

    for (int i = 0; i < ST_WORKERS; i++)
        w[i] = stress_spawn(rand_r(&seed), st);
    double end = now_ms() + seconds * 1e3;
    char req[64];
    while (now_ms() < end) {
        usleep(100000 + rand_r(&seed) % 200000);
        int i;
        switch (rand_r(&seed) % 4) {
        case 0:
            i = rand_r(&seed) % ST_WORKERS;
            kill(w[i], SIGKILL);
            stress_reap(w[i]);
            w[i] = stress_spawn(rand_r(&seed), st);
            kills++;
            break;
        case 1: {
            /*
             * 100-1300 ms. A stall of ST_LONG_STALL_US or more outlasts one hang window plus the
             * probe. Count it only when the hang rule itself is met: a job was already on the
             * ring, and neither PROGRESS nor COMPLETED_SEQ moved. A late handler gets another
             * 400 ms, still inside the stall. One rand_r draws the duration, as before.
             */
            unsigned us = 100000 + rand_r(&seed) % 1200000;
            uint64_t on_ring, progress, seq0, resets_at, resets_end;
            int stuck = 0;
            hostctl("qom-set x-fault-stall true");
            on_ring = reg("inflight");
            progress = reg("PROGRESS");
            seq0 = reg("DONE_SEQ_LO");
            resets_at = reg("resets");
            usleep(us);
            /* Read before releasing: a later start would move PROGRESS and hide the stall. */
            if (us >= ST_LONG_STALL_US && on_ring &&
                reg("PROGRESS") == progress && reg("DONE_SEQ_LO") == seq0) {
                int w;

                for (w = 0; w < 40 && reg("resets") == resets_at; w++)
                    usleep(10000);
                if (reg("PROGRESS") == progress && reg("DONE_SEQ_LO") == seq0)
                    stuck = 1;
            }
            resets_end = reg("resets");
            hostctl("qom-set x-fault-stall false");
            stalls++;
            if (us >= ST_LONG_STALL_US)
                long_stalls++;
            if (stuck) {
                long_with_job++;
                if (resets_end != resets_at)
                    long_paired++;
            }
            break;
        }
        case 2:
            hostctl("qom-set x-fault-drop-irq true");
            usleep(200000 + rand_r(&seed) % 600000);
            hostctl("qom-set x-fault-drop-irq false");
            drops++;
            break;
        case 3:
            snprintf(req, sizeof(req), "qom-set x-fault-delay-ms %u", rand_r(&seed) % 20);
            hostctl(req);
            delays++;
            break;
        }
    }
    hostctl("qom-set x-fault-delay-ms 0");
    for (int i = 0; i < ST_WORKERS; i++) {
        kill(w[i], SIGKILL);
        stress_reap(w[i]);
    }
    expect_quiescent("stress", bos0);
    if (reg("STATUS") != 0 || reg("ERROR_CODE") != 0)
        die("device not idle after stress: STATUS 0x%" PRIx64 " ERROR_CODE %" PRIu64, reg("STATUS"),
            reg("ERROR_CODE"));
    uint64_t resets = reg("resets") - resets0, lost = reg("lost_irqs") - lost0;
    printf("stress: %ds, %" PRIu64 " ok, %" PRIu64 " -ETIMEDOUT, %" PRIu64 " -EIO, %" PRIu64 " abandoned; "
           "%d kills, %d stalls (%d >= %d ms, %d with a job and frozen seq/progress, %d reset before release), "
           "%d irq drops, %d delay changes; resets +%" PRIu64 ", lost irqs +%" PRIu64 "\n",
           seconds, st->ok, st->etimedout, st->eio, st->abandoned, kills, stalls, long_stalls,
           ST_LONG_STALL_US / 1000, long_with_job, long_paired, drops, delays, resets, lost);
    if (!st->ok)
        die("stress: no job completed");
    /* The workers wait forever: a job is finished (0) or lost (-EIO), never "not finished yet". */
    if (st->etimedout)
        die("stress: %" PRIu64 " infinite WAITs returned -ETIMEDOUT (want 0: a reset job reports -EIO)",
            st->etimedout);
    /*
     * If any stall lasted >= ST_LONG_STALL_US, the run's reset count and its guilty -EIO count
     * are both non-zero. That is one total, not a count per stall: a medium stall, a second
     * reset inside one stall, or a job that arrived after the sample can increment resets too.
     * Separately, each stall that already had a job on the ring and during which neither
     * PROGRESS nor COMPLETED_SEQ changed must itself increment resets before it is released
     * (long_paired == long_with_job). A long stall on an empty ring, or one whose registers
     * moved, is in long_stalls only.
     */
    if (long_stalls && (!resets || !st->eio))
        die("stress: %d stalls of >= %d ms but resets +%" PRIu64 ", %" PRIu64 " -EIO (want both > 0)",
            long_stalls, ST_LONG_STALL_US / 1000, resets, st->eio);
    if (long_with_job != long_paired)
        die("stress: %d stalls of >= %d ms had a job and frozen seq/progress but %d reset before release",
            long_with_job, ST_LONG_STALL_US / 1000, long_paired);
    if (drops && !lost)
        die("stress: %d irq drop windows but no lost interrupt was recovered", drops);

    /* And the device still computes correctly. */
    int fd = open_node();
    run_one(fd, "max");
    close(fd);
}

/*
 * Another process submits a 4x4x64 job at least every 100 ms while one job is stuck. Pushes must not
 * postpone recovery of the ring head.
 */
#define LOAD_PUSH_MAX 256
#define LOAD_PUSH_US 50000 /* <= 100 ms between submits */

struct load_shm {
    uint64_t pushes;
    int stop;
    int go;
    int a_status;
    int a_ms;
    int64_t a_done_ns;
};

static pid_t load_a, load_b, load_fin;

static int load_flag(int *p)
{
    return __atomic_load_n(p, __ATOMIC_ACQUIRE);
}

static void load_set(int *p, int v)
{
    __atomic_store_n(p, v, __ATOMIC_RELEASE);
}

static void faults_off(void)
{
    hostctl("qom-set x-fault-stall false");
    hostctl("qom-set x-fault-error 0");
    hostctl("qom-set x-fault-drop-irq false");
}

__attribute__((noreturn, format(printf, 1, 2)))
static void load_die(const char *fmt, ...)
{
    va_list ap;

    faults_off();
    if (load_a > 0)
        kill(load_a, SIGKILL);
    if (load_b > 0)
        kill(load_b, SIGKILL);
    if (load_fin > 0)
        kill(load_fin, SIGKILL);
    if (load_a > 0)
        waitpid(load_a, NULL, 0);
    if (load_b > 0)
        waitpid(load_b, NULL, 0);
    if (load_fin > 0)
        waitpid(load_fin, NULL, 0);
    fprintf(stderr, "%s: FAIL: ", test_name);
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
    exit(1);
}

static int64_t now_ns(void)
{
    struct timespec ts;

    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000000000LL + ts.tv_nsec;
}

/* Guilty job: one stalled submit, then WAIT forever. Records the outcome in @sh and exits 0. */
static void load_guilty(struct load_shm *sh, const struct mxcase *cs)
{
    int fd = open_node();
    struct gemm g;
    double t0;
    uint64_t seq;
    int st;

    alarm(25);
    gemm_new(fd, cs, 1, &g);
    t0 = now_ms();
    seq = gemm_submit(fd, &g, 0);
    st = wait_seq(fd, seq, -1);
    sh->a_ms = (int)(now_ms() - t0 + 0.5);
    sh->a_done_ns = now_ns();
    sh->a_status = st;
    gemm_close(fd, &g);
    close(fd);
    exit(0);
}

/* Submit a small job every LOAD_PUSH_US until stop, then (after go) require each one bit-exact. */
static void load_pusher(struct load_shm *sh, const struct mxcase *cs, const char *what)
{
    int fd = open_node();
    struct bo a = bo_new(fd, cs->a_len);
    struct bo b = bo_new(fd, cs->b_len);
    struct bo *c = calloc(LOAD_PUSH_MAX, sizeof(*c));
    uint64_t *seq = calloc(LOAD_PUSH_MAX, sizeof(*seq));
    int n = 0;

    if (!c || !seq)
        die("malloc");
    memcpy(a.map, cs->a, cs->a_len);
    memcpy(b.map, cs->b, cs->b_len);
    alarm(25);
    while (!load_flag(&sh->stop) && n < LOAD_PUSH_MAX) {
        c[n] = bo_new(fd, cs->c_len);
        memset(c[n].map, 0xA5, cs->c_len);
        seq[n] = submit(fd, &a, &b, &c[n], cs->m, cs->n, cs->k);
        n++;
        __atomic_store_n(&sh->pushes, (uint64_t)n, __ATOMIC_RELEASE);
        if (load_flag(&sh->stop))
            break;
        usleep(LOAD_PUSH_US);
    }
    while (!load_flag(&sh->go))
        usleep(1000);
    for (int i = 0; i < n; i++) {
        int st = wait_seq(fd, seq[i], SEC_NS(30));
        if (st)
            die("%s: pushed job %d status %d, want 0", what, i, st);
        check_c(cs, c[i].map, what);
        bo_close(fd, &c[i]);
    }
    bo_close(fd, &a);
    bo_close(fd, &b);
    free(c);
    free(seq);
    close(fd);
    exit(0);
}

static struct load_shm *load_shm_new(void)
{
    struct load_shm *sh = mmap(NULL, sizeof(*sh), PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);

    if (sh == MAP_FAILED)
        die("mmap");
    memset(sh, 0, sizeof(*sh));
    return sh;
}

static void load_reap_pusher(pid_t p)
{
    int ws;

    if (waitpid(p, &ws, 0) < 0)
        load_die("waitpid pusher");
    load_b = 0;
    if (!WIFEXITED(ws) || WEXITSTATUS(ws))
        load_die("pusher failed (exit %d, signal %d)", WIFEXITED(ws) ? WEXITSTATUS(ws) : -1,
                 WIFSIGNALED(ws) ? WTERMSIG(ws) : 0);
}

/* Wait until @p exits or @ms pass. Returns true if it exited. */
static int load_wait_ms(pid_t p, int ms, int *status)
{
    int waited = 0;

    while (waited < ms) {
        int ws;
        pid_t r = waitpid(p, &ws, WNOHANG);

        if (r < 0)
            load_die("waitpid guilty");
        if (r == p) {
            *status = ws;
            return 1;
        }
        usleep(10000);
        waited += 10;
    }
    return 0;
}

static void test_hang_under_load(void)
{
    struct mxcase cs;
    struct load_shm *sh;
    uint64_t bos0, n;
    int ws = 0;

    load_case("small", &cs);
    if (cs.m != 4 || cs.n != 4 || cs.k != 64)
        die("small case is %ux%ux%u, want 4x4x64", cs.m, cs.n, cs.k);
    bos0 = reg("bos");
    sh = load_shm_new();
    alarm(40);
    hostctl("qom-set x-fault-stall true");
    load_a = fork_child();
    if (!load_a)
        load_guilty(sh, &cs);
    for (int i = 0; i < 400 && reg("inflight") < 1; i++)
        usleep(5000);
    if (reg("inflight") < 1)
        load_die("guilty job never reached the ring");
    load_b = fork_child();
    if (!load_b)
        load_pusher(sh, &cs, "hang_under_load");
    /* On the pre-fix driver the guilty WAIT returns only after pushes stop (~10 s). */
    if (!load_wait_ms(load_a, 10000, &ws)) {
        load_set(&sh->stop, 1);
        if (waitpid(load_a, &ws, 0) < 0)
            load_die("waitpid guilty");
    }
    load_a = 0;
    load_set(&sh->stop, 1);
    if (!WIFEXITED(ws) || WEXITSTATUS(ws))
        load_die("guilty process failed (exit %d, signal %d)", WIFEXITED(ws) ? WEXITSTATUS(ws) : -1,
                 WIFSIGNALED(ws) ? WTERMSIG(ws) : 0);
    n = __atomic_load_n(&sh->pushes, __ATOMIC_ACQUIRE);
    if (sh->a_status != -EIO)
        load_die("guilty status %d, want %d", sh->a_status, -EIO);
    printf("hang_under_load: guilty -EIO after %d ms, %" PRIu64 " jobs pushed meanwhile\n", sh->a_ms, n);
    fflush(stdout);
    faults_off();
    load_set(&sh->go, 1);
    load_reap_pusher(load_b);
    if (sh->a_ms > 2000 || n < 3)
        load_die("want <= 2000 ms and >= 3 pushes, got %d ms and %" PRIu64, sh->a_ms, n);
    expect_quiescent("hang_under_load", bos0);
}

static void test_error_under_load(void)
{
    struct mxcase cs;
    struct load_shm *sh;
    uint64_t bos0, err0, n, k;
    int64_t t_release;
    int ms, ws = 0;

    load_case("small", &cs);
    bos0 = reg("bos");
    err0 = reg("error_resets");
    sh = load_shm_new();
    alarm(30);
    hostctl("qom-set x-fault-stall true");
    load_a = fork_child();
    if (!load_a)
        load_guilty(sh, &cs);
    for (int i = 0; i < 400 && reg("inflight") < 1; i++)
        usleep(5000);
    if (reg("inflight") < 1)
        load_die("guilty job never reached the ring");
    load_b = fork_child();
    if (!load_b)
        load_pusher(sh, &cs, "error_under_load");
    for (int i = 0; i < 80 && __atomic_load_n(&sh->pushes, __ATOMIC_ACQUIRE) < 2; i++)
        usleep(5000);
    n = __atomic_load_n(&sh->pushes, __ATOMIC_ACQUIRE);
    if (n < 1)
        load_die("no job pushed before the device error");
    /* Arm before release: the next descriptor that starts fails, and the stall is still held. */
    hostctl("qom-set x-fault-error 5");
    t_release = now_ns();
    hostctl("qom-set x-fault-stall false");
    if (waitpid(load_a, &ws, 0) < 0 || !WIFEXITED(ws) || WEXITSTATUS(ws))
        load_die("guilty process failed (exit %d, signal %d)", WIFEXITED(ws) ? WEXITSTATUS(ws) : -1,
                 WIFSIGNALED(ws) ? WTERMSIG(ws) : 0);
    load_a = 0;
    load_set(&sh->stop, 1);
    n = __atomic_load_n(&sh->pushes, __ATOMIC_ACQUIRE);
    k = reg("error_resets") - err0;
    if (sh->a_status != -EIO)
        load_die("guilty status %d, want %d", sh->a_status, -EIO);
    if (sh->a_done_ns < t_release)
        load_die("guilty job finished before the stall was released");
    ms = (int)((sh->a_done_ns - t_release) / 1000000);
    printf("error_under_load: guilty -EIO after %d ms, %" PRIu64 " jobs pushed meanwhile, error resets +%" PRIu64 "\n",
           ms, n, k);
    fflush(stdout);
    faults_off();
    load_set(&sh->go, 1);
    load_reap_pusher(load_b);
    if (ms >= 500 || n < 1 || k != 1)
        load_die("want < 500 ms, >= 1 push, error resets +1; got %d ms, %" PRIu64 " pushes, +%" PRIu64, ms, n, k);
    expect_quiescent("error_under_load", bos0);
}

/*
 * The head job finishes with its completion IRQ dropped, so the timeout handler takes the
 * already-finished path, while a second job is already on the ring. That second job is then
 * stalled and another process keeps submitting. Recovery must still be the hang window measured
 * from the dropped completion, not from the last push.
 */
static void load_dropped(const struct mxcase *cs)
{
    int fd = open_node();
    struct gemm g;
    uint64_t seq;
    int st;

    alarm(25);
    gemm_new(fd, cs, 1, &g);
    seq = gemm_submit(fd, &g, 0);
    st = wait_seq(fd, seq, SEC_NS(5));
    if (st)
        die("dropped-irq job: status %d, want 0", st);
    check_c(cs, g.c[0].map, "hang_after_nohang dropped");
    gemm_close(fd, &g);
    close(fd);
    exit(0);
}

static void test_hang_after_nohang(void)
{
    struct mxcase cs;
    struct load_shm *sh;
    uint64_t bos0, lost0, calls0, seq0, resets0, base, n;
    double t_submit;
    int ws = 0, i, fws = 0;

    load_case("small", &cs);
    bos0 = reg("bos");
    lost0 = reg("lost_irqs");
    calls0 = reg("timeout_calls");
    seq0 = reg("DONE_SEQ_LO");
    resets0 = reg("resets");
    sh = load_shm_new();
    alarm(40);
    hostctl("qom-set x-fault-drop-irq true");
    t_submit = now_ms();
    load_fin = fork_child();
    if (!load_fin)
        load_dropped(&cs);
    /*
     * Wait until the device has completed the job and the watchdog has had a sample
     * (at most job_timeout_ms/4, 125 ms) in which to see COMPLETED_SEQ. The handler
     * is one period after run_job, so this stays before it on the pre-fix driver too.
     */
    for (i = 0; i < 80; i++) {
        if (reg("timeout_calls") != calls0)
            load_die("timeout handler ran before the stalled job was queued");
        if (reg("DONE_SEQ_LO") != seq0 && now_ms() - t_submit >= 160)
            break;
        usleep(5000);
    }
    if (reg("DONE_SEQ_LO") == seq0 || reg("timeout_calls") != calls0)
        load_die("dropped completion was not observed before the timeout handler");
    hostctl("qom-set x-fault-drop-irq false");
    base = reg("inflight");
    if (base < 1)
        load_die("dropped-irq job left the ring before the stall");
    hostctl("qom-set x-fault-stall true");
    load_a = fork_child();
    if (!load_a)
        load_guilty(sh, &cs);
    for (i = 0; i < 80; i++) {
        if (reg("timeout_calls") != calls0)
            load_die("timeout handler ran before both jobs were on the ring");
        if (reg("inflight") >= base + 1)
            break;
        usleep(5000);
    }
    if (reg("inflight") < base + 1)
        load_die("stalled job was not queued behind the dropped-irq job");
    /* The already-finished no-hang retires the first job. Only then do pushes start. */
    for (i = 0; i < 400; i++) {
        if (reg("lost_irqs") >= lost0 + 1)
            break;
        if (reg("resets") != resets0)
            load_die("reset before the lost-interrupt no-hang");
        usleep(5000);
    }
    if (reg("lost_irqs") < lost0 + 1)
        load_die("dropped IRQ was not recovered as a lost interrupt");
    load_b = fork_child();
    if (!load_b)
        load_pusher(sh, &cs, "hang_after_nohang");
    if (!load_wait_ms(load_a, 10000, &ws)) {
        load_set(&sh->stop, 1);
        if (waitpid(load_a, &ws, 0) < 0)
            load_die("waitpid guilty");
    }
    load_a = 0;
    load_set(&sh->stop, 1);
    if (!WIFEXITED(ws) || WEXITSTATUS(ws))
        load_die("guilty process failed (exit %d, signal %d)", WIFEXITED(ws) ? WEXITSTATUS(ws) : -1,
                 WIFSIGNALED(ws) ? WTERMSIG(ws) : 0);
    n = __atomic_load_n(&sh->pushes, __ATOMIC_ACQUIRE);
    if (sh->a_status != -EIO)
        load_die("guilty status %d, want %d", sh->a_status, -EIO);
    printf("hang_after_nohang: guilty -EIO after %d ms, %" PRIu64 " jobs pushed meanwhile\n", sh->a_ms, n);
    fflush(stdout);
    faults_off();
    load_set(&sh->go, 1);
    load_reap_pusher(load_b);
    if (waitpid(load_fin, &fws, 0) < 0)
        load_die("waitpid dropped-irq job");
    load_fin = 0;
    if (!WIFEXITED(fws) || WEXITSTATUS(fws))
        load_die("dropped-irq job failed (exit %d, signal %d)", WIFEXITED(fws) ? WEXITSTATUS(fws) : -1,
                 WIFSIGNALED(fws) ? WTERMSIG(fws) : 0);
    if (sh->a_ms > 2000 || n < 3)
        load_die("want <= 2000 ms and >= 3 pushes, got %d ms and %" PRIu64, sh->a_ms, n);
    if (reg("lost_irqs") < lost0 + 1)
        load_die("lost_irqs did not record the dropped completion");
    expect_quiescent("hang_after_nohang", bos0);
}

/* ---- shared BO, uapi negatives, extreme values ---- */

static int ioctl_rc(int fd, unsigned long req, void *p)
{
    return ioctl(fd, req, p) ? -errno : 0;
}

static void want_errno(const char *what, int got, int want)
{
    if (got != want)
        die("%s: got %d (%s), want %d", what, got, strerror(got < 0 ? -got : got), want);
}

/* One BO, A/B/C at distinct non-zero aligned offsets. Two jobs share it while both are on the ring. */
struct op_off {
    uint64_t a, b, c;
};

static uint64_t layout_job(uint64_t base, const struct mxcase *cs, struct op_off *o)
{
    if (!base || (base & 31))
        die("layout base %" PRIu64 " is not a non-zero 32-byte offset", base);
    o->a = base;
    o->b = (base + cs->a_len + 31) & ~(uint64_t)31;
    o->c = (o->b + cs->b_len + 3) & ~(uint64_t)3;
    if (!o->a || !o->b || !o->c || o->a == o->b || o->b == o->c)
        die("A, B and C offsets are not distinct and non-zero");
    if ((o->a | o->b) & 31 || (o->c & 3))
        die("a/b offset not 32-byte aligned or c offset not 4-byte aligned");
    return (o->c + cs->c_len + 31) & ~(uint64_t)31;
}

static uint64_t submit_off(int fd, uint32_t handle, const struct op_off *o, const struct mxcase *cs)
{
    struct drm_mxcore_submit s = {
        .a_handle = handle, .b_handle = handle, .c_handle = handle,
        .a_offset = o->a, .b_offset = o->b, .c_offset = o->c,
        .m = cs->m, .n = cs->n, .k = cs->k,
    };
    int r = submit_raw(fd, &s);
    if (r)
        die("SUBMIT offsets a=%" PRIu64 " b=%" PRIu64 " c=%" PRIu64 ": %s", o->a, o->b, o->c, strerror(-r));
    if (!s.seq)
        die("SUBMIT returned seq 0");
    return s.seq;
}

static void test_shared_bo_offsets(void)
{
    struct mxcase cs;
    struct op_off o[2];
    uint64_t seq[2], next, inf;
    int fd, j;
    size_t bo_size;

    load_case("small", &cs);
    next = layout_job(32, &cs, &o[0]);
    next = layout_job(next, &cs, &o[1]);
    if (o[0].a == o[1].a || o[0].b == o[1].b || o[0].c == o[1].c)
        die("the two jobs do not use different offsets");
    bo_size = (size_t)((o[1].c + cs.c_len + 4095) & ~(uint64_t)4095);

    fd = open_node();
    struct bo bo = bo_new(fd, bo_size);
    for (j = 0; j < 2; j++) {
        memcpy((uint8_t *)bo.map + o[j].a, cs.a, cs.a_len);
        memcpy((uint8_t *)bo.map + o[j].b, cs.b, cs.b_len);
        memset((uint8_t *)bo.map + o[j].c, 0xA5, cs.c_len);
    }
    /*
     * Hold the device so both jobs are on the ring together. The hang window is 500 ms and
     * starts when the first job is pushed; leave the stall before that.
     */
    hostctl("qom-set x-fault-stall true");
    for (j = 0; j < 2; j++)
        seq[j] = submit_off(fd, bo.handle, &o[j], &cs);
    inf = reg_wait("inflight", 2, 200);
    if (inf < 2) {
        hostctl("qom-set x-fault-stall false");
        die("the two jobs were not in flight together (inflight %" PRIu64 ")", reg("inflight"));
    }
    hostctl("qom-set x-fault-stall false");
    for (j = 0; j < 2; j++) {
        int st = wait_seq(fd, seq[j], SEC_NS(5));
        if (st)
            die("shared job %d: wait status %d", j, st);
        check_c(&cs, (uint32_t *)((uint8_t *)bo.map + o[j].c), "shared_bo_offsets");
    }
    bo_close(fd, &bo);
    close(fd);
    printf("%s: bit-exact, 2 submits with non-zero offsets\n", test_name);
}

static void test_uapi_negatives(void)
{
    int fd = open_node();
    struct bo a = bo_new(fd, 4096), b = bo_new(fd, 4096), c = bo_new(fd, 4096);
    const struct drm_mxcore_submit good = {
        .a_handle = a.handle, .b_handle = b.handle, .c_handle = c.handle, .m = 4, .n = 4, .k = 64,
    };
    int n = 0;

    /* bad b_handle: unknown handle is -ENOENT (include/uapi/drm/mxcore_accel.h:54) */
    {
        struct drm_mxcore_submit s = good;
        s.b_handle = 9999;
        want_errno("bad b_handle", submit_raw(fd, &s), -ENOENT);
        n++;
    }
    /* MMAP_OFFSET bad handle: unknown handle is -ENOENT (include/uapi/drm/mxcore_accel.h:42) */
    {
        struct drm_mxcore_bo_mmap_offset mo = { .handle = 9999 };
        want_errno("MMAP_OFFSET bad handle", ioctl_rc(fd, DRM_IOCTL_MXCORE_BO_MMAP_OFFSET, &mo), -ENOENT);
        n++;
    }
    /* misaligned b_offset: a/b offsets are 32-byte aligned, else -EINVAL (include/uapi/drm/mxcore_accel.h:54) */
    {
        struct drm_mxcore_submit s = good;
        s.b_offset = 16;
        want_errno("misaligned b_offset", submit_raw(fd, &s), -EINVAL);
        n++;
    }
    /* past-end b_offset: the operand must lie inside its buffer, else -EINVAL (include/uapi/drm/mxcore_accel.h:54) */
    {
        struct drm_mxcore_submit s = good;
        s.b_offset = 1ULL << 32;
        want_errno("past-end b_offset", submit_raw(fd, &s), -EINVAL);
        n++;
    }
    /* a offset overflow: the operand must lie inside its buffer, else -EINVAL (include/uapi/drm/mxcore_accel.h:54) */
    {
        struct drm_mxcore_submit s = good;
        s.a_offset = UINT64_MAX - 31;
        want_errno("a offset overflow", submit_raw(fd, &s), -EINVAL);
        n++;
    }
    /* c offset overflow: the operand must lie inside its buffer, else -EINVAL (include/uapi/drm/mxcore_accel.h:54) */
    {
        struct drm_mxcore_submit s = good;
        s.c_offset = UINT64_MAX - 3;
        want_errno("c offset overflow", submit_raw(fd, &s), -EINVAL);
        n++;
    }
    /* BO_CREATE of 64 MiB + 1: a size above 64 MiB is -EINVAL (include/uapi/drm/mxcore_accel.h:31) */
    {
        struct drm_mxcore_bo_create cr = { .size = (64ULL << 20) + 1 };
        want_errno("BO_CREATE 64 MiB + 1", ioctl_rc(fd, DRM_IOCTL_MXCORE_BO_CREATE, &cr), -EINVAL);
        n++;
    }
    /* BO_CREATE pad != 0 is -EINVAL (include/uapi/drm/mxcore_accel.h:31) */
    {
        struct drm_mxcore_bo_create cr = { .size = 4096, .pad = 1 };
        want_errno("BO_CREATE pad", ioctl_rc(fd, DRM_IOCTL_MXCORE_BO_CREATE, &cr), -EINVAL);
        n++;
    }
    /* MMAP_OFFSET pad != 0 is -EINVAL (include/uapi/drm/mxcore_accel.h:43) */
    {
        struct drm_mxcore_bo_mmap_offset mo = { .handle = a.handle, .pad = 1 };
        want_errno("MMAP_OFFSET pad", ioctl_rc(fd, DRM_IOCTL_MXCORE_BO_MMAP_OFFSET, &mo), -EINVAL);
        n++;
    }
    /* WAIT seq 0, which is never handed out, is -EINVAL (include/uapi/drm/mxcore_accel.h:81) */
    {
        struct drm_mxcore_wait w = { .seq = 0, .timeout_ns = 0 };
        want_errno("WAIT seq 0", ioctl_rc(fd, DRM_IOCTL_MXCORE_WAIT, &w), -EINVAL);
        n++;
    }
    /*
     * WAIT pad != 0 is -EINVAL (include/uapi/drm/mxcore_accel.h:81). The seq was handed out, so a
     * missing pad check would return success instead of -EINVAL.
     */
    {
        struct drm_mxcore_submit s = good;
        struct drm_mxcore_wait w;
        int r = submit_raw(fd, &s);
        if (r)
            die("setup submit: %s", strerror(-r));
        if (wait_seq(fd, s.seq, SEC_NS(5)))
            die("setup wait");
        w = (struct drm_mxcore_wait){ .seq = s.seq, .timeout_ns = 0, .pad = 1 };
        want_errno("WAIT pad", ioctl_rc(fd, DRM_IOCTL_MXCORE_WAIT, &w), -EINVAL);
        n++;
    }

    /* Valid minimum shape k=32, m=1, n=1, bit-exact against the host reference. */
    {
        struct mxcase cs;
        struct gemm g;
        uint64_t seq;
        int st;
        load_case("min1", &cs);
        if (cs.m != 1 || cs.n != 1 || cs.k != 32)
            die("min1 is %ux%ux%u, want 1x1x32", cs.m, cs.n, cs.k);
        gemm_new(fd, &cs, 1, &g);
        seq = gemm_submit(fd, &g, 0);
        st = wait_seq(fd, seq, SEC_NS(5));
        if (st)
            die("minimum shape: wait status %d", st);
        check_c(&cs, g.c[0].map, "minimum shape");
        gemm_close(fd, &g);
    }

    bo_close(fd, &a);
    bo_close(fd, &b);
    bo_close(fd, &c);
    close(fd);
    printf("%s: %d negative cases ok, minimum shape ok\n", test_name, n);
}

static void count_expected(const struct mxcase *cs, unsigned *nan, unsigned *inf, unsigned *sub,
                           unsigned *negzero)
{
    size_t i, n = (size_t)cs->m * cs->n;
    *nan = *inf = *sub = *negzero = 0;
    for (i = 0; i < n; i++) {
        uint32_t w = cs->c[i];
        uint32_t exp = (w >> 23) & 0xFF;
        uint32_t frac = w & 0x7FFFFF;
        if (exp == 0xFF && frac)
            (*nan)++;
        else if (w == 0x7F800000u || w == 0xFF800000u)
            (*inf)++;
        else if (exp == 0 && frac)
            (*sub)++;
        /* +0 is 0x00000000. Only the negative-zero encoding counts. */
        if (w == 0x80000000u)
            (*negzero)++;
    }
}

/* e is the MXZ0 trailer the host generator appended after C. Absent trailer fails the test. */
static uint32_t read_zero_from_negzero(const char *name, const struct mxcase *cs)
{
    char path[256], mag[4];
    long payload;
    uint32_t e = 0;
    FILE *f;

    snprintf(path, sizeof(path), "/tests/cases/%s.bin", name);
    f = fopen(path, "rb");
    if (!f)
        die("open %s: %s", path, strerror(errno));
    payload = 16 + (long)cs->a_len + (long)cs->b_len + (long)cs->c_len;
    if (fseek(f, 0, SEEK_END) || ftell(f) != payload + 8 || fseek(f, payload, SEEK_SET) ||
        fread(mag, 1, 4, f) != 4 || memcmp(mag, "MXZ0", 4) || fread(&e, 4, 1, f) != 1) {
        fclose(f);
        die("%s: MXZ0 trailer missing", path);
    }
    fclose(f);
    return e;
}

static void test_gemm_extremes(void)
{
    struct mxcase cs;
    struct gemm g;
    unsigned nan, inf, sub, negzero, elems;
    uint32_t e;
    uint64_t seq;
    int fd, st;

    load_case("extremes", &cs);
    if (cs.k < 64)
        die("extremes k=%u, want >= 64", cs.k);
    elems = cs.m * cs.n;
    count_expected(&cs, &nan, &inf, &sub, &negzero);
    e = read_zero_from_negzero("extremes", &cs);
    if (!nan || !inf || !sub || !e || negzero)
        die("expected counts nan %u inf %u subnormal %u negzero %u zero_from_negzero %u",
            nan, inf, sub, negzero, e);

    fd = open_node();
    gemm_new(fd, &cs, 1, &g);
    seq = gemm_submit(fd, &g, 0);
    st = wait_seq(fd, seq, SEC_NS(5));
    if (st)
        die("extremes: wait status %d", st);
    check_c(&cs, g.c[0].map, "gemm_extremes");
    gemm_close(fd, &g);
    close(fd);
    printf("%s: bit-exact, %u elements, nan %u inf %u subnormal %u negzero %u zero_from_negzero %u\n",
           test_name, elems, nan, inf, sub, negzero, e);
}

/* ---- dispatch ---- */

static const struct test {
    const char *name;
    int nargs;              /* arguments after the name (in test_args) */
    void (*fn)(void);
    const char *help;
} tests[] = {
    { "small", 0, test_case,
      "one GEMM from /tests/cases/small.bin, bit-exact" },
    { "max", 0, test_case,
      "one GEMM from /tests/cases/max.bin, bit-exact" },
    { "multi", 0, test_multi,
      "4 processes x 16 queued submits, all correct, all seqs completed" },
    { "threads", 0, test_threads,
      "4 threads submit and wait on one fd for 10 s with jobs queued, all correct, all seqs completed" },
    { "bad", 0, test_bad,
      "every invalid submit -> -EINVAL/-ENOENT and no device activity" },
    { "uapi_negatives", 0, test_uapi_negatives,
      "header-documented errno for each RR-m19 negative, then k=32 m=1 n=1 bit-exact" },
    { "shared_bo_offsets", 0, test_shared_bo_offsets,
      "one BO, A/B/C at non-zero offsets, two jobs in flight, bit-exact" },
    { "gemm_extremes", 0, test_gemm_extremes,
      "NaN, Inf, subnormal and zero-from-minus-zero, bit-exact" },
    { "close_queued", 0, test_close_queued,
      "close + unmap every BO while the job is queued; job still completes" },
    { "wait_timeout", 0, test_wait_timeout,
      "WAIT 10 ms on a stalled device -> -ETIMEDOUT, then recovers" },
    { "lost_irq", 0, test_lost_irq,
      "completion IRQ dropped -> job recovered by the timeout handler, no reset" },
    { "reset_waiting", 0, test_reset_waiting,
      "stalled device, two waiting processes -> reset, nobody hangs past 2 s" },
    { "stall_inflight", 0, test_stall_inflight,
      "a started job stalls -> reset about one timeout period after PROGRESS stops, not two" },
    { "pause_at_timeout", 0, test_pause_at_timeout,
      "device pauses 600 ms (timeout 500) then finishes -> no reset, bit-exact" },
    { "hang_under_load", 0, test_hang_under_load,
      "stalled head, another process submits: guilty -EIO within 2 s, pushes bit-exact" },
    { "error_under_load", 0, test_error_under_load,
      "device error while another process submits: -EIO via the error path, pushes bit-exact" },
    { "hang_after_nohang", 0, test_hang_after_nohang,
      "lost-interrupt no-hang, then a stalled head while another process submits: -EIO within 2 s" },
    { "kill_inflight", 0, test_kill_inflight,
      "SIGKILL a process with 8 jobs on the ring; they outlive it, then complete; others unaffected, all freed" },
    { "stress", 1, test_stress,
      "SECONDS: random submits / kills / fault toggles for SECONDS, then every invariant holds" },
};

static void usage(void)
{
    fprintf(stderr, "usage: mxgemm_test TEST [ARG]\n");
    for (size_t i = 0; i < ARRAY_SIZE(tests); i++)
        fprintf(stderr, "  %-17s %s\n", tests[i].name, tests[i].help);
}

int main(int argc, char **argv)
{
    const struct test *t = NULL;
    for (size_t i = 0; argc >= 2 && i < ARRAY_SIZE(tests); i++)
        if (!strcmp(argv[1], tests[i].name))
            t = &tests[i];
    if (argc < 2) {
        usage();
        die("no test given");
    }
    if (!t) {
        usage();
        die("unknown test %s", argv[1]);
    }
    if (argc != 2 + t->nargs) {
        usage();
        die("%s takes %d argument(s), got %d", t->name, t->nargs, argc - 2);
    }
    test_name = argv[1];
    test_args = argv + 2;
    setvbuf(stdout, NULL, _IOLBF, 0);
    t->fn();
    return 0;
}
