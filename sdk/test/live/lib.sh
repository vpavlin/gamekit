# Shared by two-node.sh and first-move.sh: two isolated logosctl 0.4 sessions (a, b) under $R, each with the
# official Delivery + RLN modules and gk_mp_probe. Source it, then call setup_sessions.
LOGOSCTL=${LOGOSCTL:-$HOME/private-ai-proto/vendor-lgx/logosctl-0.4.0/logosctl-x86_64.AppImage}
DEPS=${DEPS:-$HOME/rel1215/deps}
PROBE_LGX=${PROBE_LGX:?the gk_mp_probe .lgx}
R=${R:-/tmp/gkmp/run}          # a literal run directory: each session's HOME lives under it
T=${STEP_TIMEOUT:-600}
M=gk_mp_probe
case "$R" in /tmp/?*) ;; *) echo "R must be under /tmp"; exit 1;; esac
ctl() { local s=$1; shift; HOME=$R/$s/home LOGOSCTL_CONFIG_DIR=$R/$s/cfg QT_QPA_PLATFORM=offscreen timeout 120 "$LOGOSCTL" "$@"; }
res() { python3 -c 'import json,sys
raw=[l for l in sys.stdin.read().strip().splitlines() if l.strip()]
d=json.loads(raw[-1]); r=d.get("result",d) if isinstance(d,dict) else d
for _ in range(3):
  if isinstance(r,str):
    try: r=json.loads(r)
    except Exception: break
print(r if isinstance(r,str) else json.dumps(r))'; }
call() { local s=$1; shift; ctl $s call $M "$@" -j 2>/dev/null | res; }
field() { python3 -c "import json,sys
try: d=json.load(sys.stdin)
except Exception: print(''); sys.exit()
for k in sys.argv[1].split('.'): d=d.get(k) if isinstance(d,dict) else None
print(d if not isinstance(d,(dict,list)) else json.dumps(d))" "$1"; }
log() { echo "[$(date -u +%H:%M:%S)] $*"; }
now() { date +%s; }
stop_all() { for s in a b; do [ -d $R/$s/cfg ] && ctl $s daemon stop >/dev/null 2>&1 || true; done; }
trap stop_all EXIT

start_session() {   # s, storage port
  local s=$1 port=$2
  ctl $s daemon start --detach >/dev/null
  sleep 4; local f=$R/$s/home/.logos_storage/config.json
  if [ -f "$f" ]; then ctl $s daemon stop >/dev/null; python3 -c "import json,sys; p=sys.argv[1]; d=json.load(open(p)); d['listen-port']=int(sys.argv[2]); json.dump(d,open(p,'w'))" "$f" $port; ctl $s daemon start --detach >/dev/null; fi
}
load_modules() { local s=$1; ctl $s module load delivery_module >/dev/null || true; ctl $s module load $M >/dev/null; }
wait_for() {   # what, timeout, command...
  local what=$1 to=$2 t0; shift 2; t0=$(now)
  until "$@"; do [ $(( $(now)-t0 )) -gt $to ] && { log "FAIL: $what after $to s"; return 1; }; sleep 2; done
  log "$what after $(( $(now)-t0 )) s"
}
node_up() { local p; p=$(call $1 state | field delivery.peers); [ "${p:-0}" -ge 1 ] 2>/dev/null; }   # green needs a Store answer: only once a room asks
phase_is() { [ "$(call $1 state | field phase)" = "$2" ]; }
both_over() { phase_is a over && phase_is b over; }

setup_sessions() {
  stop_all
  rm -rf "$R"
  for s in a b; do mkdir -p $R/$s/home $R/$s/cfg; done
  port=8471
  for s in a b; do
    start_session $s $port; port=$((port+1))
    for x in $DEPS/libp2p_module-*.lgx $DEPS/membership_allocation_client_module-*.lgx $DEPS/rln_lez_module-*.lgx $DEPS/rln_module-*.lgx $DEPS/delivery_module-0.4*.lgx "$PROBE_LGX"; do
      ctl $s install "$x" -y >/dev/null || { echo "install failed: $x"; exit 1; }
    done
    load_modules $s
    call $s state >/dev/null   # starts the Delivery node
  done
  both_up() { node_up a && node_up b; }
  wait_for "both Delivery nodes up" $T both_up
  for s in a b; do log "$s delivery: $(call $s state | field delivery.text) | peers $(call $s state | field delivery.peers)"; done
}
