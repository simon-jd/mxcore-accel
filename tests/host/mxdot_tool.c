// Check mx_dot vector files (contracts/mx_dot.md format) against mxdot_ref, and optionally against the RTL backend.
// Usage: mxdot_tool [--rtl LIB.so] FILE.vec...
//   Prints "checked N mismatches M"; exit 1 on any mismatch or parse error, or if no line was checked (N = 0).
//   --rtl: every line also goes through mxdot_rtl_dot (one block at a time) and, in batches, through
//   mxdot_rtl_dot_n (blocks streamed back to back); both must equal the expected value.
#define _POSIX_C_SOURCE 200809L
#include <ctype.h>
#include <dlfcn.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "mxdot_ref.h"
#include "../../rtl-backend/mxdot_rtl.h"

static int hexval(int c) { return isdigit(c) ? c - '0' : (c >= 'a' && c <= 'f') ? c - 'a' + 10 : -1; }

static int parse_hex(const char *s, int ndig, uint8_t *out_be)
{
    for (int i = 0; i < ndig; i += 2) {
        int h = hexval(s[i]), l = hexval(s[i + 1]);
        if (h < 0 || l < 0) return -1;
        out_be[i / 2] = (uint8_t)(h << 4 | l);
    }
    return 0;
}

// 32 hex digits, most significant first (element 31's nibble first) -> C layout (byte j = elements 2j, 2j+1).
static int parse_elems(const char *s, uint8_t e[16])
{
    uint8_t be[16];
    if (strspn(s, "0123456789abcdef") != 32 || parse_hex(s, 32, be)) return -1;
    for (int j = 0; j < 16; j++) e[j] = be[15 - j];
    return 0;
}

struct rtl {
    void *ctx;
    uint32_t (*dot)(void *, const uint8_t *, uint8_t, const uint8_t *, uint8_t);
    int (*dot_n)(void *, size_t, const uint8_t *, size_t, const uint8_t *, size_t, uint32_t *);
    uint64_t (*cycles)(void *);
};

#define BATCH 4096
static uint8_t slot_a[BATCH][32], slot_b[BATCH][32];
static uint32_t want_b[BATCH], got_b[BATCH];
static size_t nb;
static double t_single, t_stream;
static long n_single;

static double now(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec * 1e-9;
}

static long flush_batch(struct rtl *r)
{
    long bad = 0;
    if (!nb) return 0;
    double t0 = now();
    if (r->dot_n(r->ctx, nb, slot_a[0], 32, slot_b[0], 32, got_b)) {
        fprintf(stderr, "mxdot_rtl_dot_n: no progress\n");
        exit(1);
    }
    t_stream += now() - t0;
    for (size_t i = 0; i < nb; i++)
        if (got_b[i] != want_b[i] && bad++ < 10)
            fprintf(stderr, "batch item %zu: mxdot_rtl_dot_n %08x expected %08x\n", i, got_b[i], want_b[i]);
    nb = 0;
    return bad;
}

int main(int argc, char **argv)
{
    long checked = 0, bad = 0, errors = 0;
    struct rtl r = { 0 }, *rp = NULL;
    int f = 1;

    if (argc > 2 && !strcmp(argv[1], "--rtl")) {
        void *h = dlopen(argv[2], RTLD_NOW | RTLD_LOCAL);
        if (!h) { fprintf(stderr, "%s\n", dlerror()); return 1; }
        int (*abi)(void) = (int (*)(void))dlsym(h, "mxdot_rtl_abi");
        void *(*mk)(void) = (void *(*)(void))dlsym(h, "mxdot_rtl_new");
        r.dot = (uint32_t (*)(void *, const uint8_t *, uint8_t, const uint8_t *, uint8_t))dlsym(h, "mxdot_rtl_dot");
        r.dot_n = (int (*)(void *, size_t, const uint8_t *, size_t, const uint8_t *, size_t, uint32_t *))
                  dlsym(h, "mxdot_rtl_dot_n");
        r.cycles = (uint64_t (*)(void *))dlsym(h, "mxdot_rtl_cycles");
        if (!abi || !mk || !r.dot || !r.dot_n || !r.cycles || abi() != MXDOT_RTL_ABI) {
            fprintf(stderr, "%s: missing symbols or ABI mismatch\n", argv[2]);
            return 1;
        }
        r.ctx = mk();
        if (!r.ctx) { fprintf(stderr, "mxdot_rtl_new failed\n"); return 1; }
        rp = &r;
        f = 3;
    }

    for (; f < argc; f++) {
        FILE *fp = fopen(argv[f], "r");
        if (!fp) { perror(argv[f]); return 1; }
        char line[512];
        long ln = 0;
        while (fgets(line, sizeof line, fp)) {
            ln++;
            char *hash = strchr(line, '#');
            if (hash) *hash = 0;
            char a[64], sa[16], b[64], sb[16], ex[16], extra[8];
            int n = sscanf(line, "%63s %15s %63s %15s %15s %7s", a, sa, b, sb, ex, extra);
            if (n <= 0) continue;
            uint8_t ae[16], bea[16], sab[1], sbb[1], exb[4];
            if (n != 5 || strlen(sa) != 2 || strlen(sb) != 2 || strlen(ex) != 8 ||
                parse_elems(a, ae) || parse_elems(b, bea) || parse_hex(sa, 2, sab) || parse_hex(sb, 2, sbb) ||
                parse_hex(ex, 8, exb)) {
                if (errors++ < 5) fprintf(stderr, "%s:%ld: parse error\n", argv[f], ln);
                continue;
            }
            uint32_t want = (uint32_t)exb[0] << 24 | exb[1] << 16 | exb[2] << 8 | exb[3];
            uint32_t got = mxdot_ref(ae, sab[0], bea, sbb[0]);
            checked++;
            if (got != want && bad++ < 10)
                fprintf(stderr, "%s:%ld: mxdot_ref %08x expected %08x\n", argv[f], ln, got, want);
            if (!rp) continue;

            double t0 = now();
            got = rp->dot(rp->ctx, ae, sab[0], bea, sbb[0]);
            t_single += now() - t0;
            n_single++;
            if (got != want && bad++ < 10)
                fprintf(stderr, "%s:%ld: mxdot_rtl_dot %08x expected %08x\n", argv[f], ln, got, want);
            memcpy(slot_a[nb], ae, 16);
            slot_a[nb][16] = sab[0];
            memcpy(slot_b[nb], bea, 16);
            slot_b[nb][16] = sbb[0];
            want_b[nb++] = want;
            if (nb == BATCH) bad += flush_batch(rp);
        }
        fclose(fp);
    }
    if (rp) {
        bad += flush_batch(rp);
        printf("rtl: %ld blocks one at a time (%.0f ns each), streamed (%.0f ns each), %llu cycles\n",
               n_single, n_single ? t_single * 1e9 / n_single : 0.0, n_single ? t_stream * 1e9 / n_single : 0.0,
               (unsigned long long)rp->cycles(rp->ctx));
    }
    printf("checked %ld mismatches %ld parse-errors %ld\n", checked, bad, errors);
    if (!checked) {
        // No files, or files with no vector line: nothing was compared, so this is not a pass.
        fprintf(stderr, "mxdot_tool: no vector lines checked\n");
        return 1;
    }
    return (bad || errors) ? 1 : 0;
}
