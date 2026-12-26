#!/usr/bin/env bash
# Changes made in the DISPLAY pages reach the race of the same run: car detail to full and shadows to 2x on page 2, back to
# the main menu, then a driven race.   tools/menu_race_check.sh [BIN]   (default bin-smoke/eod)
cd "$(dirname "$0")/.."; B="${1:-bin-smoke/eod}"
P=3000:start:200,6000:down:150,6700:down:150,7400:down:150,8500:a:200,11500:down:150,12500:a:200,15500:down:150,16200:down:150,16900:down:150,18000:a:200
P=$P,22500:a:200,26000:down:150,26800:right:150,27600:down:150,28400:right:150,31000:b:200,34500:b:200,38000:b:200,41000:up:150,41700:up:150,42400:up:150
for t in $(seq 44000 3000 71000); do P=$P,$t:start:200; done
EOD_AUTOPILOT=1 EOD_TELEMETRY=1 tools/shots.sh menurace 125 "$P" "$B"; L=work/shots/menurace/run.log; bad=0
for w in 'menu: game.car_detail = 1' 'menu: game.shadow_reach = 1' 'option car detail: car' 'option shadow reach x2.0' 'overlays.res'; do
  grep -qF "$w" $L || { echo "FAIL: not in the log: $w"; bad=1; }
done
a=$(grep -nF 'menu: game.car_detail = 1' $L | head -n 1 | cut -d: -f1); b=$(grep -nF 'option car detail: car' $L | head -n 1 | cut -d: -f1)
[ "${a:-0}" -lt "${b:-0}" ] || { echo "FAIL: the change did not come before the race used it"; bad=1; }
grep -aE '^\[HANG\] no flip|\[CRASH\]' $L | head -n 3 | grep . && bad=1
[ $bad = 0 ] && echo PASS; exit $bad
