#!/bin/sh
# Normalise a serial start-up log for comparison with baseline.log (task 1.1).
# Usage: sh normalise.sh < log > log.n
#
# Blanks what changes from boot to boot without a code change:
#   - the wall-clock prefix "hh:mm:ss.cc " that serialmon adds
#   - the build date and time in the banner
#   - the boot id (random per boot)
#   - the monitor's "[  sss.uuuuuu]" time stamps
#   - "icmp:" lines (their timing relative to STATUS lines varies)
#   - Circle's USB scan line "xhciroot: Port N: Unknown speed" (depends on what is plugged in)
#   - the encoder position "pos=<n>" (depends on where the shaft is)
# and sorts the four "mcore: CPU core N ..." lines, which come in no fixed order.
tr -d '\r' | grep -av '^$' |
sed -E -e 's/^[0-9]{2}:[0-9]{2}:[0-9]{2}\.[0-9]+ //' \
       -e 's/built [A-Z][a-z]{2} [ 0-9]{2} [0-9]{4} [0-9:]{8}/built <T>/' \
       -e 's/boot id [0-9A-F]{8}/boot id <ID>/' \
       -e 's/\[ *[0-9]+\.[0-9]+\]/[t]/' \
       -e 's/pos=[0-9]+/pos=<P>/g' |
grep -av -e '^icmp:' -e '^xhciroot: Port [0-9]*: Unknown speed' |
awk 'function flush(  i, j, t) {
         for (i = 1; i < n; i++)                       # insertion sort, n <= 4
             for (j = i; j > 0 && m[j-1] > m[j]; j--) { t = m[j]; m[j] = m[j-1]; m[j-1] = t }
         for (i = 0; i < n; i++) print m[i]
         n = 0
     }
     /^mcore: CPU core/ { m[n++] = $0; next }
     { flush(); print }
     END { flush() }'
