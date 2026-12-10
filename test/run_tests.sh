#!/bin/sh
# Host tests: real ACARS recordings (from acarsdec's test.wav, resampled to 8 kHz) and synthetic
# signals with noise, AF band-pass and sample-rate error; then the whole app in the loader stand-in.
# Needs gcc, python3 with numpy + scipy.  Usage: sh test/run_tests.sh [acarsdec-test.wav]
set -e
cd "$(dirname "$0")/.."
B=build/test; mkdir -p $B
CC=${CC:-gcc}
$CC -O2 -Wall -DACARS_HOST -DACARS_LIBC -Isrc test/rxtest.c src/acars_rx.c src/acars_msg.c src/util.c -o $B/rxtest -lm
$CC -O2 -Wall -DACARS_HOST -DACARS_LIBC -Isrc -Isdk test/emu.c src/acars_app.c src/acars_rx.c src/acars_msg.c \
    src/rxhist.c src/country.c src/util.c -o $B/emu -lm
fail=0
check() {   # file expected-blocks
    got=$($B/rxtest "$1" | tail -1 | sed 's/blocks=\([0-9]*\).*/\1/')
    if [ "$got" -lt "$2" ]; then echo "FAIL $1: $got < $2"; fail=1; else echo "ok   $1: $got blocks"; fi
}
if [ -n "$1" ]; then
    python3 -I - "$1" $B <<'PY'
import sys, numpy as np, scipy.io.wavfile as w, scipy.signal as s
r, d = w.read(sys.argv[1]); d = d.reshape(len(d), -1)
for c in range(d.shape[1]):
    y = s.resample_poly(d[:, c].astype(float), 8000, r)
    w.write("%s/real%d.wav" % (sys.argv[2], c), 8000, (y / max(1, abs(y).max()) * 20000).astype(np.int16))
PY
    for f in $B/real*.wav; do check $f 1; done
fi
python3 test/gen_acars.py $B/clean.wav --msgs 20 && check $B/clean.wav 20
i=0
for snr in 10 20; do for bp in "300 3400" "300 2700"; do for ppm in 0 300; do
    i=$((i+1)); python3 test/gen_acars.py $B/n$i.wav --snr $snr --bp $bp --ppm $ppm --msgs 30 --seed $i
    check $B/n$i.wav 28
done; done; done
python3 -c "
import numpy as np, scipy.io.wavfile as w
w.write('$B/noise.wav', 8000, np.random.default_rng(5).normal(0, 5000, 8000 * 300).astype(np.int16))"
n=$($B/rxtest $B/noise.wav | tail -1 | sed 's/blocks=\([0-9]*\).*/\1/')
if [ "$n" -ne 0 ]; then echo "FAIL noise: $n false blocks"; fail=1; else echo "ok   5 min noise: no false block"; fi
rm -rf $B/sd; $B/emu $B/n1.wav -d $B/sd | tail -9
grep -q "LFPG > EDDF" $B/sd/ACARS.TXT && grep -q "alt 36000 ft (ADS-C)" $B/sd/ACARS.TXT && echo "ok   app log" || { echo "FAIL app log"; fail=1; }
exit $fail
