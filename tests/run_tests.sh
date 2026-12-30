#!/bin/sh
# SPDX-License-Identifier: MPL-2.0
# Builds the simulator, makes test music in code and runs the scripts in tests/, and the sync library's own test.
# Needs gcc, ffmpeg, python3 with numpy, scipy, pyfatfs and Pillow.   tests/run_tests.sh [NAME...]
cd "$(dirname "$0")/.." || exit 1
mkdir -p tests/out
printf '#!/bin/sh\nexec gcc "$@" -std=gnu99 -U_GNU_SOURCE -D_DEFAULT_SOURCE -w\n' > tests/out/hostcc && chmod +x tests/out/hostcc
CC="$PWD/tests/out/hostcc" ./build.sh --host > tests/out/build.log 2>&1 || { tail -20 tests/out/build.log; exit 1; }
[ -f tests/out/stick.img ] || python3 tests/make_test_drive.py > tests/out/drive.log 2>&1 || { tail -5 tests/out/drive.log; exit 1; }
gcc -std=gnu99 -w -Iapp tests/fm1jam_test.c -lm -o tests/out/fm1jam_test && tests/out/fm1jam_test > tests/out/fm1jam.log 2>&1 \
    && echo "ok    fm1jam" || { echo "FAIL  fm1jam (tests/out/fm1jam.log)"; bad=1; }
gcc -std=gnu11 -w -Ibase/bsp/chip -Ibase/bsp/tests/stub tests/usb_again_test.c -o tests/out/usb_again_test \
    && tests/out/usb_again_test > tests/out/usb_again.log 2>&1 \
    && echo "ok    usb_again" || { echo "FAIL  usb_again (tests/out/usb_again.log)"; bad=1; }
gcc -std=gnu99 -w -Iapp tests/grid_test.c -lm -o tests/out/grid_test && tests/out/grid_test > tests/out/grid_test.log 2>&1 \
    && echo "ok    grid_test" || { echo "FAIL  grid_test (tests/out/grid_test.log)"; bad=1; }
[ $# -gt 0 ] || set -- browse cue loops pitch rolls slip mac macpads jam1 jam2 jam3 fader rescan grid jam4 menu fader_four fader_keys fader_kinds fader_lost fader_set fader_two
for t; do
    mkdir -p "tests/out/$t"
    { app/build/host/fm1dj3000_host "tests/$t.txt" "tests/out/$t" > "tests/out/$t.log" 2>&1; echo $? > "tests/out/$t.rc"; } &
done
wait
for t; do
    if [ "$(cat "tests/out/$t.rc")" = 0 ] && ! grep -q FAIL "tests/out/$t.log"; then echo "ok    $t ($(grep -c ' ok ' "tests/out/$t.log") checks)"
    else echo "FAIL  $t"; grep FAIL "tests/out/$t.log" | head -5; bad=1; fi
done
exit ${bad:-0}
