#!/usr/bin/env bash
# Live check of the start of a game (docs/multiplayer.md, "As built (step 3)"): how the roster and the first
# act reach the joiner B, run after run. Two isolated logosctl 0.4 sessions as in two-node.sh (lib.sh).
#   MODE=game (default): A creates a Nim room, B joins, A signs the roster as soon as B has the open, both
#     play; per run: when B subscribed, how (live / Store page) and when the roster and A's first act reached B.
#     EARLY=1: A signs the roster while B is still joining, so it and the first act go out around B's subscribe().
#   MODE=ping: A creates a room, B joins, A sends unsigned pings every 100 ms right away; when the first one
#     reaches B live says how long after subscribe() B's node really listens.
# usage: PROBE_LGX=... [RUNS=5] [MODE=game|ping] [GAP=0 (s between B having the open and the roster)] [EARLY=1 [LEAD=0.3]] sdk/test/live/first-move.sh
set -euo pipefail
source "$(dirname "$0")/lib.sh"
RUNS=${RUNS:-5}
MODE=${MODE:-game}
GAP=${GAP:-0}
EARLY=${EARLY:-0}   # 1: A signs the roster while B's join is under way (LEAD s after it starts), as a lobby would
LEAD=${LEAD:-0.3}
setup_sessions
PA=$(call a info | field pub); PB=$(call b info | field pub)
round_ge() { local r; r=$(call $1 state | field round); [ "${r:-0}" -ge $2 ]; }

analyse() {   # run, a trace, b trace, b state
  python3 - "$@" <<'PY'
import json,sys
run,ta,tb,sb=sys.argv[1],json.load(open(sys.argv[2])),json.load(open(sys.argv[3])),json.load(open(sys.argv[4]))
ea,eb=ta["events"],tb["events"]
sub=next((e["at"] for e in eb if e["ev"]=="subscribe"),None)
def sent(kind,rnd=None):
    return next((e for e in ea if e["ev"]=="send" and e.get("kind")==kind and (rnd is None or e.get("round")==rnd)),None)
def got(kind,rnd=None):
    return [e for e in eb if e["ev"] in ("live","store") and e.get("kind")==kind and (rnd is None or e.get("round")==rnd)]
def rel(t): return "-" if t is None or sub is None else f"+{t-sub} ms"
if ta.get("mode")=="ping" or any(e.get("kind")=="ping" for e in ea):
    ps=[e for e in ea if e["ev"]=="send" and e.get("kind")=="ping"]
    live=sorted((e for e in eb if e["ev"]=="live" and e.get("kind")=="ping"),key=lambda e:e["at"])
    first=live[0] if live else None
    print(f"run {run}: B subscribe() returned {rel(tb['upAt'] or None)}; pings sent {rel(ps[0]['at'] if ps else None)}..{rel(ps[-1]['at'] if ps else None)}, "
          f"{len(live)}/{len(ps)} reached B live; first live: ping {first['n'] if first else '-'} (sent {rel(first['when']) if first else '-'}, arrived {rel(first['at']) if first else '-'})")
    sys.exit()
for kind,rnd in (("roster",None),("act",0)):
    s=sent(kind,rnd); g=got(kind,rnd)
    first=min(g,key=lambda e:e["at"]) if g else None
    how="never" if not first else "%s %s (%s ms after the send)" % (first["ev"], rel(first["at"]), first["at"]-s["at"] if s else "?")
    name=kind+("" if rnd is None else " r0")
    print(f"run {run}: {name}: A sent {rel(s['at'] if s else None)} ok={s and s['ok']} outcome={s and s.get('outcome')!r}; B got it {how}; copies {[e['ev'] for e in sorted(g,key=lambda e:e['at'])]}")
m0=[m for m in sb["moves"] if m["round"]==0 and not m["mine"]]
pages=[e for e in eb if e["ev"]=="page"]
print(f"run {run}: B: subscribe at {sub}, Delivery said subscribed {rel(tb['upAt'] or None)}; Store pages {[(rel(p['asked']),p['n']) for p in pages]}; "
      f"first move's latency at B {m0[0]['ms'] if m0 else '-'} ms; problems {tb['problems']}")
PY
}

for i in $(seq 1 $RUNS); do
  ROOM=$(call a create str:nim 'str:{"stones":21}' str:120000 | field room)
  log "run $i: A created $ROOM"
  if [ "$MODE" = ping ]; then
    call b join str:nim str:$ROOM >/dev/null
    call a ping str:80 str:100 >/dev/null
    sleep 12
  else
    if [ "$EARLY" = 1 ]; then   # A seats B while B is still joining: the roster and the first act go out around B's subscribe()
      call a autoplay str:1 >/dev/null
      call b join str:nim str:$ROOM >/dev/null &
      sleep $LEAD; call a roster "str:[\"$PA\",\"$PB\"]" >/dev/null; wait
    else
      call b join str:nim str:$ROOM >/dev/null
      wait_for "B has A's open" 60 phase_is b "waiting for the roster" || true
      [ "$GAP" != 0 ] && sleep $GAP
      call a roster "str:[\"$PA\",\"$PB\"]" >/dev/null
    fi
    for s in a b; do call $s autoplay str:1 >/dev/null; done
    wait_for "B past round 0" 150 round_ge b 1 || true
    for s in a b; do call $s autoplay str:0 >/dev/null; done
  fi
  call a trace > $R/fm$i-a.json; call b trace > $R/fm$i-b.json; call b state > $R/fm$i-bs.json
  analyse $i $R/fm$i-a.json $R/fm$i-b.json $R/fm$i-bs.json || true
done
echo "RESULT: done"
