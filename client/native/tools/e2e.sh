#!/usr/bin/env bash
# End-to-end: real relay + two bots. Usage: tools/e2e.sh <relay-binary> <bot-binary>
set -euo pipefail
RELAY=$1; BOT=$2; PORT=${PORT:-27999}
"$RELAY" 127.0.0.1:$PORT & RP=$!
trap 'kill $RP 2>/dev/null || true' EXIT
sleep 0.5
"$BOT" 127.0.0.1 $PORT 1 4 1000 200 > /tmp/x4mp_a.out & A=$!   # orbiter
sleep 0.3
"$BOT" 127.0.0.1 $PORT 1 3 0 > /tmp/x4mp_b.out & B=$!          # observer, leaves first
"$BOT" 127.0.0.1 $PORT 2 2 0 > /tmp/x4mp_c.out                 # different sector
wait $A $B
cat /tmp/x4mp_a.out /tmp/x4mp_b.out /tmp/x4mp_c.out
python3 - <<'P'
import re
b=open('/tmp/x4mp_b.out').read(); a=open('/tmp/x4mp_a.out').read(); c=open('/tmp/x4mp_c.out').read()
m=re.search(r'updates=(\d+)',b); assert m and int(m.group(1))>=30, "B saw too few updates"
r=re.search(r'REMOTE id=\d+ radius=([\d.]+)',b); assert r and abs(float(r.group(1))-1000)<30, "interpolated radius off"
assert 'despawns=1' in a, "A should see B despawn"
assert 'REMOTE' not in c, "sector isolation broken"
print("E2E PASS")
P
