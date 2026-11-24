// SPDX-License-Identifier: GPL-2.0-only
/*
 * Guest-side tests for the mxcore-accel driver (static binary, built by scripts/build-guest-tests.sh).
 *
 *   mxgemm_test small|max          one GEMM from /tests/cases/{small,max}.bin, bit-exact
 *   mxgemm_test multi              4 processes x 16 queued submits, all correct, all seqs completed
 *   mxgemm_test bad                every invalid submit -> -EINVAL and no device activity
 *   mxgemm_test close_queued       close + unmap every BO while the job is queued; job still completes
 *   mxgemm_test wait_timeout       WAIT 10 ms on a stalled device -> -ETIMEDOUT, then recovers
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include "drm.h"
#include "mxcore_accel.h"

#define NODE "/dev/accel/accel0"
#define REGS "/sys/kernel/debug/mxcore/regs"

static const char *test_name = "mxgemm_test";

static void die(const char *fmt, ...)
{
    va_list ap;
    fprintf(stderr, "%s: FAIL: ", test_name);
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
    exit(1);
}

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

static void run_one(int fd, const char *name)
{
    struct mxcase cs;
    load_case(name, &cs);
    struct bo a = bo_new(fd, cs.a_len), b = bo_new(fd, cs.b_len), c = bo_new(fd, cs.c_len);
    memcpy(a.map, cs.a, cs.a_len);
    memcpy(b.map, cs.b, cs.b_len);
    memset(c.map, 0xA5, cs.c_len);
    uint64_t seq = submit(fd, &a, &b, &c, cs.m, cs.n, cs.k);
    int st = wait_seq(fd, seq, 10LL * 1000 * 1000 * 1000);
    if (st)
        die("%s: wait status %d", name, st);
    check_c(&cs, c.map, name);
    printf("%s: %ux%ux%u seq %" PRIu64 " bit-exact\n", name, cs.m, cs.n, cs.k, seq);
    bo_close(fd, &a);
    bo_close(fd, &b);
    bo_close(fd, &c);
}

#define MP_PROCS 4
#define MP_JOBS 16

static void multi_child(int id)
{
    char name[16];
    snprintf(name, sizeof(name), "mp%d", id);
    int fd = open_node();
    struct mxcase cs;
    load_case(name, &cs);
    struct bo a = bo_new(fd, cs.a_len), b = bo_new(fd, cs.b_len), c[MP_JOBS];
    uint64_t seq[MP_JOBS];
    memcpy(a.map, cs.a, cs.a_len);
    memcpy(b.map, cs.b, cs.b_len);
    for (int j = 0; j < MP_JOBS; j++) {
        c[j] = bo_new(fd, cs.c_len);
        memset(c[j].map, 0xA5, cs.c_len);
        seq[j] = submit(fd, &a, &b, &c[j], cs.m, cs.n, cs.k);
        if (j && seq[j] <= seq[j - 1])
            die("%s: seq not increasing (%" PRIu64 " after %" PRIu64 ")", name, seq[j], seq[j - 1]);
    }
    for (int j = MP_JOBS - 1; j >= 0; j--) {   /* wait out of order on purpose */
        int st = wait_seq(fd, seq[j], 30LL * 1000 * 1000 * 1000);
        if (st)
            die("%s job %d: status %d", name, j, st);
    }
    for (int j = 0; j < MP_JOBS; j++) {
        check_c(&cs, c[j].map, name);
        bo_close(fd, &c[j]);
    }
    bo_close(fd, &a);
    bo_close(fd, &b);
    close(fd);
    exit(0);
}

static void test_multi(void)
{
    uint64_t done0 = reg("DONE_SEQ_LO");
    pid_t pids[MP_PROCS];
    for (int i = 0; i < MP_PROCS; i++) {
        pids[i] = fork();
        if (pids[i] < 0)
            die("fork");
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
    if (submit_raw(fd, &s) || wait_seq(fd, s.seq, 5LL * 1000 * 1000 * 1000))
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
    load_case("small", &cs);
    uint64_t bos0 = reg("bos");
    struct bo a = bo_new(fd, cs.a_len), b = bo_new(fd, cs.b_len), c = bo_new(fd, cs.c_len);
    memcpy(a.map, cs.a, cs.a_len);
    memcpy(b.map, cs.b, cs.b_len);
    hostctl("qom-set x-fault-stall true");
    uint64_t seq = submit(fd, &a, &b, &c, cs.m, cs.n, cs.k);
    bo_close(fd, &a);
    bo_close(fd, &b);
    bo_close(fd, &c);
    if (reg("bos") != bos0 + 3)
        die("BOs freed while their job is queued (bos %" PRIu64 ", want %" PRIu64 ")", reg("bos"), bos0 + 3);
    hostctl("qom-set x-fault-stall false");
    int st = wait_seq(fd, seq, 5LL * 1000 * 1000 * 1000);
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
    load_case("small", &cs);
    struct bo a = bo_new(fd, cs.a_len), b = bo_new(fd, cs.b_len), c = bo_new(fd, cs.c_len);
    memcpy(a.map, cs.a, cs.a_len);
    memcpy(b.map, cs.b, cs.b_len);
    memset(c.map, 0xA5, cs.c_len);
    hostctl("qom-set x-fault-stall true");
    uint64_t seq = submit(fd, &a, &b, &c, cs.m, cs.n, cs.k);
    int st = wait_seq(fd, seq, 10LL * 1000 * 1000);
    if (st != -ETIMEDOUT)
        die("stalled WAIT 10 ms: status %d, want %d", st, -ETIMEDOUT);
    st = wait_seq(fd, seq, 0);
    if (st != -ETIMEDOUT)
        die("stalled WAIT poll: status %d, want %d", st, -ETIMEDOUT);
    hostctl("qom-set x-fault-stall false");
    st = wait_seq(fd, seq, 5LL * 1000 * 1000 * 1000);
    if (st)
        die("WAIT after clearing the stall: status %d", st);
    check_c(&cs, c.map, "wait_timeout");
    printf("wait_timeout: -ETIMEDOUT while stalled, completed after\n");
    bo_close(fd, &a);
    bo_close(fd, &b);
    bo_close(fd, &c);
    close(fd);
}

int main(int argc, char **argv)
{
    if (argc != 2)
        die("usage: mxgemm_test small|max|multi|bad|close_queued|wait_timeout");
    test_name = argv[1];
    setvbuf(stdout, NULL, _IOLBF, 0);
    if (!strcmp(argv[1], "small") || !strcmp(argv[1], "max")) {
        int fd = open_node();
        run_one(fd, argv[1]);
        close(fd);
    } else if (!strcmp(argv[1], "multi")) {
        test_multi();
    } else if (!strcmp(argv[1], "bad")) {
        test_bad();
    } else if (!strcmp(argv[1], "close_queued")) {
        test_close_queued();
    } else if (!strcmp(argv[1], "wait_timeout")) {
        test_wait_timeout();
    } else {
        die("unknown test %s", argv[1]);
    }
    return 0;
}
