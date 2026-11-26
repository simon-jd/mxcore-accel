#!/usr/bin/env bash
# Scan a guest serial log for kernel splats. Exit 0 if there is none, 1 (and list them) otherwise.
# Usage: scripts/check-serial.sh <serial.log>    (run-vm.sh calls it; scripts/test-check-serial.sh tests it)
set -euo pipefail
SERIAL="$1"

PATTERNS='BUG:|KASAN:|WARNING:|possible recursive locking|Kernel panic|kmemleak: [0-9]+ new suspected'
PATTERNS="$PATTERNS"'|INFO: task .* blocked for more than|general protection fault|Oops:|UBSAN:|detected stalls on CPU'
PATTERNS="$PATTERNS"'|self-detected stall on CPU|detected expedited stalls on CPUs/tasks'
splat="$(grep -aE "$PATTERNS" "$SERIAL" | grep -v 'BUG: KCSAN:' | head -5 || true)"
# KCSAN also reports long-known benign races in unrelated core code (n_tty, ...). Fail only on reports
# whose stacks touch our driver or the DRM / dma-fence / scheduler code it uses; list the others.
# Frames below an interrupt-entry frame (asm_common_interrupt, asm_sysvec_*) belong to whatever task the
# interrupt landed on, not to the racing access, so they are skipped until the next access header.
# A report cut off before "Reported by" (VM killed while printing, or the next report
# starting) is classified when the next BUG: KCSAN header arrives, and at the end of the log.
kcsan="$(awk '/BUG: KCSAN:/ { if (inrep) print (ours ? "OURS " : "other ") hdr
              inrep = 1; hdr = $0; ours = 0; skip = 0 }
              inrep && /(by task [0-9]+|by interrupt) on cpu [0-9]+:[[:space:]]*$/ { skip = 0 }
              inrep && !skip && /mxcore|drm_|dma_fence|dma_resv|drm_sched/ { ours = 1 }
              inrep && /asm_common_interrupt|asm_sysvec_/ { skip = 1 }
              inrep && /Reported by Kernel Concurrency Sanitizer/ { print (ours ? "OURS " : "other ") hdr; inrep = 0 }
              END { if (inrep) print (ours ? "OURS " : "other ") hdr }' "$SERIAL")"
if [ -n "$kcsan" ]; then
    echo "run-vm: KCSAN reports:"; echo "$kcsan"
    ours="$(echo "$kcsan" | grep '^OURS' | head -5 || true)"
    if [ -n "$ours" ]; then splat="$splat${splat:+
}$ours"; fi
fi
if [ -n "$splat" ]; then
    echo "run-vm: kernel splat:"; echo "$splat"; exit 1
fi
