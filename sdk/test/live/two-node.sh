#!/usr/bin/env bash
# Live test of gk::mp over the real Logos Delivery 0.4 (logos.test): two isolated logosctl 0.4 sessions
# (A, B) on one machine, each with official delivery_module + RLN modules and the gk_mp_probe module
# (build.sh). Plays a Nim game, then a Highbid game with B restarted mid-game (it resumes from its log
# and the Store); prints every move's latency at the receiver. Stops both daemons at the end.
# usage: PROBE_LGX=... DEPS=... LOGOSCTL=... sdk/test/live/two-node.sh
set -euo pipefail
source "$(dirname "$0")/lib.sh"
setup_sessions
PA=$(call a info | field pub); PB=$(call b info | field pub)

report() {   # game
  for s in a b; do
    call $s state > $R/$1-$s.json
    python3 - "$R/$1-$s.json" "$s" <<'PY'
import json,sys
d=json.load(open(sys.argv[1]))
ms=sorted((m for m in d["moves"] if not m["mine"] and not m.get("log")), key=lambda m:(m["round"],m["seat"]))
lat=[m["ms"] for m in ms]
print(f'  {sys.argv[2]}: phase={d["phase"]} round={d["round"]} winners={d["winners"]} state={d["state"][:12]} messages={d["messages"]} counters={d["counters"]}')
if lat:
  s=sorted(lat); print(f'     latency of {len(lat)} moves from the other seat (ms): min {s[0]} median {s[len(s)//2]} max {s[-1]}')
  print('     ' + ' '.join(f'r{m["round"]}/{m["slot"]}:{m["ms"]}' for m in ms))
PY
  done
  [ "$(field state < $R/$1-a.json)" = "$(field state < $R/$1-b.json)" ] && log "$1: both nodes agree" || { log "$1: FAIL the nodes disagree"; return 1; }
}

rc=0
# ---- Nim ----
ROOM=$(call a create str:nim 'str:{"stones":21,"take":3}' str:120000 | field room)
log "A created a nim room $ROOM"
call b join str:nim str:$ROOM >/dev/null
wait_for "B has A's open" $T phase_is b "waiting for the roster" || rc=1
call a roster "str:[\"$PA\",\"$PB\"]" >/dev/null
for s in a b; do call $s autoplay str:1 >/dev/null; done
t0=$(now)
wait_for "nim over on both" $T both_over || rc=1
log "nim took $(( $(now)-t0 )) s"
report nim || rc=1
for s in a b; do call $s autoplay str:0 >/dev/null; done

# ---- Highbid, B restarted mid-game ----
ROOM=$(call a create str:highbid 'str:{"rounds":4}' str:120000 | field room)
log "A created a highbid room $ROOM"
call b join str:highbid str:$ROOM >/dev/null
wait_for "B has A's open" $T phase_is b "waiting for the roster" || rc=1
call a roster "str:[\"$PA\",\"$PB\"]" >/dev/null
for s in a b; do call $s autoplay str:1 >/dev/null; done
round_ge() { local r; r=$(call $1 state | field round); [ "${r:-0}" -ge $2 ]; }
wait_for "highbid round 3 on B" $T round_ge b 3 || rc=1
call b state > $R/highbid-b-before.json
log "B before the restart: round $(field round < $R/highbid-b-before.json), $(field messages < $R/highbid-b-before.json) messages"
log "stopping B"; ctl b daemon stop >/dev/null || true
sleep ${AWAY:-20}
log "A while B is away: round $(call a state | field round)"
log "starting B again"; ctl b daemon start --detach >/dev/null; load_modules b
t0=$(now)
call b join str:highbid str:$ROOM >/dev/null
log "B right after join (log only): round $(call b state | field round), $(call b state | field messages) messages"
call b autoplay str:1 >/dev/null
wait_for "B's Delivery up again" $T node_up b || rc=1
wait_for "highbid over on both" $T both_over || rc=1
log "highbid finished $(( $(now)-t0 )) s after B came back"
report highbid || rc=1

for s in a b; do
  L=$R/$s/cfg/logs/daemon.log
  [ -f $L ] && { echo "--- $s log: $(wc -l < $L) lines; gk lines:"; grep -E "gk delivery|gk_mp_probe" $L | tail -8 | cut -c1-220; }
done
[ $rc = 0 ] && echo "RESULT: PASS" || echo "RESULT: FAIL"
exit $rc
