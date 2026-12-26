#!/usr/bin/env bash
# Does a higher resolution add detail? The race at 3x with full-size frame dumps, measured: the share of the picture's
# vertical detail finer than 1x can hold (DESIGN.md, "Resolution above 1x": 0.06-0.09% when the scene is cut back to 1x,
# 0.27% and up when it isn't). FAIL under 0.15% in more than one of the four frames; exit 2 when
# pictures are missing (nothing measured). AntBox's Native renderer writes full-size dumps only from 087936dd on.   tools/scale_check.sh [BIN]
cd "$(dirname "$0")/.."; B="${1:-bin-smoke/eod}"; O=$PWD/work/scale; mkdir -p "$O"; rm -f "$O"/f*
echo 2100 2700 3300 3900 > "$O/list.txt"
S=""; for t in $(seq 10000 3000 34000); do S="$S${S:+,}$t:start:200"; done
EOD_AUTOPILOT=1 RECOMP_DISPLAY_WIDESCREEN=1 RECOMP_RENDER_SCALE=3 \
RECOMP_DEBUG="fb_dump=$O/f,fb_dump_at=@$O/list.txt,fb_dump_host=1${EOD_CHECK_DEBUG:+,$EOD_CHECK_DEBUG}" tools/shots.sh scale 120 "$S" "$B"     # 72 s was too short on a busy PC
mogrify -format pgm -colorspace Gray "$O"/*host*.bmp || exit 1
python3 - "$O" <<'PY'
import sys, glob, cmath, math
def pgm(f):
    d = open(f, 'rb').read(); p = d.split(None, 4); w, h = int(p[1]), int(p[2]); return w, h, d[len(d) - w * h:]
low = n = 0
for f in sorted(glob.glob(sys.argv[1] + '/*host*.pgm')):
    w, h, px = pgm(f); s = h // 480; y0, m = 60 * s, 380 * s; hi = tot = 0.0
    # 24 columns; the energy above 1x's limit is what a brick-wall low-pass leaves, by plain DFT over the low bins
    for c in range(24):
        x = w * (c + 1) // 26; col = [px[(y0 + i) * w + x] for i in range(m)]; a = sum(col) / m
        col = [(v - a) * (0.5 - 0.5 * math.cos(2 * math.pi * i / m)) for i, v in enumerate(col)]
        e = sum(v * v for v in col) - sum(col) ** 2 / m; lo = 0.0     # without the average
        for k in range(1, m // (2 * s) + 1):
            r = cmath.exp(-2j * math.pi * k / m); z = 0j
            for v in reversed(col): z = z * r + v
            lo += 2 * abs(z) ** 2 / m
        tot += e; hi += max(e - lo, 0)
    q = 100 * hi / tot; n += 1; low += q < 0.15
    print('%s %dx%d: %.3f%% of the vertical detail is beyond 1x' % (f.split('/')[-1], w, h, q))
if n != 4: print('NOT MEASURED: %d of 4 pictures (run cut short?)' % n); sys.exit(2)
print('PASS' if low <= 1 else 'FAIL'); sys.exit(low > 1)
PY
