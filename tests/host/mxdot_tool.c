// Check mx_dot vector files (contracts/mx_dot.md format) against mxdot_ref.
// Usage: mxdot_tool FILE.vec...   Prints "checked N mismatches M"; exit 1 on any mismatch or parse error.
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <ctype.h>
#include "mxdot_ref.h"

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

int main(int argc, char **argv)
{
    long checked = 0, bad = 0, errors = 0;
    for (int f = 1; f < argc; f++) {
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
        }
        fclose(fp);
    }
    printf("checked %ld mismatches %ld parse-errors %ld\n", checked, bad, errors);
    return (bad || errors) ? 1 : 0;
}
