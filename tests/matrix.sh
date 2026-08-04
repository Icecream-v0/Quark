#!/bin/bash
# hch full-matrix test. Requires: ./hch built, mock_api.py, python3.
cd /home/user/hch
echo "=== T-matrix: $(date) ==="
rm -f hch; make 2>&1 | grep -E "built|error"   # always test the static shipping binary
mkdir -p /tmp/mtx; cd /tmp/mtx
MOCK=http://127.0.0.1:8399
export ANTHROPIC_API_KEY=mock ANTHROPIC_BASE_URL=$MOCK
HCH=/home/user/hch/hch
PP=0; FF=0
ok(){ PP=$((PP+1)); echo "PASS  $1"; }
bad(){ FF=$((FF+1)); echo "FAIL  $1"; }
chk(){ if eval "$2" >/dev/null 2>&1; then ok "$1"; else bad "$1: [$2]"; fi; }

pkill -f 'mock_ap[i].py' 2>/dev/null; pkill -f 'flakyserv' 2>/dev/null
pkill -f 'http.serv[e]r 84' 2>/dev/null; pkill -f 'mock_mc[p].py' 2>/dev/null; sleep 0.3
python3 /home/user/hch/mock_api.py 8399 >/dev/null 2>&1 & MP=$!
sleep 0.8

# ---- A. core ----
$HCH --selftest 2>&1 | tail -1 | grep -q "0 failed" && ok "A1 selftest 0 fails" || bad "A1 selftest"
chk "A2 version works" "$HCH --version | grep -q 0.8.0"

# ---- B. headless anthropic ----
OUT=$($HCH -q -y "run the mock command" 2>&1); echo "$OUT" | grep -q "MOCK_OK. Done" && ok "B1 headless tool loop" || bad "B1 $OUT"
$HCH -q -y "x" >/dev/null 2>&1; [ $? -eq 0 ] && ok "B2 exit 0" || bad "B2 exit"
ANTHROPIC_API_KEY=bad $HCH -q -y "x" >/dev/null 2>&1; [ $? -ne 0 ] && ok "B3 401 -> nonzero exit" || bad "B3 no 401"
ANTHROPIC_API_KEY=bad $HCH -q -y "x" 2>&1 | grep -qiE "x-api-key|invalid|401" && ok "B4 clean 401 message" || bad "B4"

# ---- C. openai path ----
OUT=$(OPENAI_API_KEY=mock OPENAI_BASE_URL=$MOCK/v1 $HCH -p openai -q -y "run the mock command" 2>&1)
echo "$OUT" | grep -q "Got MOCK_OK" && ok "C1 openai tool loop" || bad "C1 $OUT"

# ---- D. modes ----
OUT=$($HCH -q -y --mode plan "run the mock command" 2>&1)
echo "$OUT" | grep -q "disabled in plan mode" && ok "D1 plan-mode writes blocked" || bad "D1: $OUT"
OUT=$($HCH -q -y --mode ask "run the mock command" 2>&1)
echo "$OUT" | grep -q "disabled in ask mode" && ok "D2 ask-mode tools blocked" || bad "D2: $OUT"
OUT=$($HCH -q -y --mode build "run the mock command" 2>&1)
echo "$OUT" | grep -q "MOCK_OK" && ok "D3 build mode ok" || bad "D3"

# ---- E. auto mode ----
OUT=$($HCH -q -a "run it" 2>&1); echo "$OUT" | grep -q "TASK_COMPLETE" && ok "E1 auto stops on token" || bad "E1 $OUT"

# ---- F. REPL scripted ----
OUT=$(printf '/mode plan\n/mode build\n/model m1\n/provider openai\n/provider anthropic\n/tools off\n/tools on\n/yolo\n/yolo\n/clear\n/status\n/nope\n/quit\n' | $HCH 2>/dev/null)
echo "$OUT" | grep -q "mode: plan" && echo "$OUT" | grep -q "unknown command /nope" && echo "$OUT" | grep -q "mode        build" && ok "F1 repl commands" || bad "F1"
OUT=$(printf '!echo SHELLMARK\n/title\n/quit\n' | $HCH 2>/dev/null); echo "$OUT" | grep -q SHELLMARK && ok "F2 shell escape" || bad "F2"

# ---- G. conversation memory across REPL turns (context grows) ----
OUT=$(printf 'first turn\nsecond turn\n/status\n/quit\n' | $HCH -y 2>/dev/null | grep messages)
echo "$OUT" | grep -qE "messages +(6|7|8|9|1[0-9])" && ok "G1 context accumulates ($OUT)" || bad "G1: $OUT"

# ---- H. memory under load (15 turns) ----
{ for i in $(seq 1 15); do echo "turn $i"; done; echo /status; echo /quit; } | $HCH -y 2>/dev/null > /tmp/mtx/load.out
MEM=$(grep memory /tmp/mtx/load.out | grep -oP '[0-9.]+')
awk "BEGIN{exit !($MEM < 10)}" && ok "H1 RSS under load ${MEM}MB < 10MB" || bad "H1 RSS ${MEM}MB"

# ---- M. parity features (memory/skills/todos/webfetch/sessions/compact/cache) ----
rm -rf memproj && mkdir memproj && cd memproj
printf '# Notes\nPROJECT_SECRET_KIWIFRUIT\n' > CLAUDE.md
OUT=$(printf '/memory\n/quit\n' | $HCH 2>/dev/null)
echo "$OUT" | grep -q PROJECT_SECRET_KIWIFRUIT && ok "M1 project memory loads CLAUDE.md" || bad "M1"
mkdir -p .hch/skills; printf 'ladder SKILLMARK_42\n' > .hch/skills/ponytail.md
OUT=$(printf '/skill load ponytail\n/skill\n/quit\n' | $HCH 2>/dev/null)
echo "$OUT" | grep -q "skill loaded: ponytail" && echo "$OUT" | grep -q "active: ponytail" && ok "M2 skill load/list" || bad "M2: $OUT"
OUT=$(printf '/skill load nosuch_thing\n/quit\n' | $HCH 2>/dev/null)
echo "$OUT" | grep -q "skill not found" && ok "M3 missing skill handled" || bad "M3"
OUT=$($HCH -q -y "playtodo now" 2>&1)
echo "$OUT" | grep -q "\[>\] write tests" && echo "$OUT" | grep -q "(0/2 done)" && ok "M4 todo_write tool" || bad "M4: $OUT"

# ---- S. skill store (web install / hub / remove) ----
FH=/tmp/mtx/fakehome; rm -rf $FH; mkdir -p $FH/.hch/skills /tmp/mtx/skillroot
printf '# webskill\nAlways answer WEBSKILL_RULE.\n' > /tmp/mtx/skillroot/cool-skill.md
( cd /tmp/mtx/skillroot && python3 -m http.server 8472 >/dev/null 2>&1 & echo $! > /tmp/mtx/sk.pid )
sleep 0.6
OUT=$(cd /tmp/mtx && HOME=$FH $HCH <<'EOF' 2>/dev/null
/skill get http://127.0.0.1:8472/cool-skill.md
/quit
EOF
)
echo "$OUT" | grep -q "installed skill: cool-skill" && [ -f $FH/.hch/skills/cool-skill.md ] && ok "S1 skill get URL" || bad "S1: $OUT"
printf 'cool-skill http://127.0.0.1:8472/cool-skill.md\nzebra http://127.0.0.1:8472/cool-skill.md\n' > $FH/.hch/skills.index
OUT=$(cd /tmp/mtx && HOME=$FH $HCH <<'EOF' 2>/dev/null
/skill hub
/skill get zebra
/quit
EOF
)
echo "$OUT" | grep -q "zebra" && echo "$OUT" | grep -q "installed skill: zebra" && [ -f $FH/.hch/skills/zebra.md ] && ok "S2 hub + get by name" || bad "S2: $OUT"
OUT=$(cd /tmp/mtx && HOME=$FH $HCH <<'EOF' 2>/dev/null
/skill load zebra
/skill rm zebra
/skill
/quit
EOF
)
echo "$OUT" | grep -q "removed skill: zebra" && echo "$OUT" | grep -q "active: (none)" && [ ! -f $FH/.hch/skills/zebra.md ] && ok "S3 rm auto-unloads active" || bad "S3: $OUT"
OUT=$(cd /tmp/mtx && HOME=$FH $HCH <<'EOF' 2>/dev/null
/skill get http://127.0.0.1:8472/nope.md
/skill rm nosuch
/quit
EOF
)
echo "$OUT" | grep -q "http 404" && echo "$OUT" | grep -q "no such skill" && [ ! -f $FH/.hch/skills/nope.md ] && ok "S4 404+missing rm safe" || bad "S4: $OUT"
kill "$(cat /tmp/mtx/sk.pid)" 2>/dev/null

# ---- X. MCP client (stdio JSON-RPC) ----
mkdir -p /tmp/mtx/mcpdir && cd /tmp/mtx/mcpdir && rm -rf .hch
mkdir -p .hch
cat > .hch/mcp.json <<EOF
{"mcpServers":{"test":{"command":"python3","args":["/home/user/hch/tests/mock_mcp.py"]}}}
EOF
OUT=$($HCH -q -y "usemcp please" 2>&1); cd /tmp/mtx
echo "$OUT" | grep -q "MCP_ECHO_OK hello-mcp" && ok "X1 mcp tool call works" || bad "X1: $OUT"
OUT=$(cd /tmp/mtx/mcpdir && $HCH -q -y --mode plan "usemcp please" 2>&1); cd /tmp/mtx
echo "$OUT" | grep -q "disabled in plan mode" && ok "X2 mcp tool plan-gated" || bad "X2: $OUT"
OUT=$(cd /tmp/mtx/mcpdir && printf '/mcp\n/quit\n' | $HCH 2>/dev/null); cd /tmp/mtx
echo "$OUT" | grep -q "mcp__test__ping" && echo "$OUT" | grep -q "test" && ok "X3 /mcp lists server+tools" || bad "X3: $OUT"

# ---- V. image input (vision) ----
echo "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mP8z8BQDwAEhQGAhKmMIQAAAABJRU5ErkJggg==" | base64 -d > /tmp/mtx/px.png
OUT=$($HCH -q -y -i /tmp/mtx/px.png "visiontest" 2>&1)
echo "$OUT" | grep -q "IMAGE_OK" && ok "V1 image attached & seen" || bad "V1: $OUT"
OUT=$($HCH -q -y -i /tmp/mtx/nope.png "visiontest" 2>&1)
echo "$OUT" | grep -q "IMAGE_MISSING" && echo "$OUT" | grep -qi "cannot read" && ok "V2 missing image warns, no crash" || bad "V2: $OUT"

# ---- W. web_search tool ----
mkdir -p /tmp/mtx/ddgroot
cat > /tmp/mtx/ddgroot/ddg <<'EOF'
<html><body>
<a class="result__a" href="https://duckduckgo.com/l/?uddg=https%3A%2F%2Fexample.com%2Fhch&rut=zzz">DuckTitle Hch</a>
<a class="result__a" href="https://second.org/doc">DuckTitle Second</a>
</body></html>
EOF
( cd /tmp/mtx/ddgroot && python3 -m http.server 8473 >/dev/null 2>&1 & echo $! > /tmp/mtx/ddg.pid )
sleep 0.5
OUT=$(HCH_SEARCH_URL="http://127.0.0.1:8473/ddg?q=" $HCH -q -y "searchtest please" 2>&1)
echo "$OUT" | grep -q "DuckTitle Hch — https://example.com/hch" && ok "W1 web_search returns results" || bad "W1: $OUT"
kill "$(cat /tmp/mtx/ddg.pid)" 2>/dev/null

# ---- H. hook matchers + session events ----
mkdir -p /tmp/mtx/hookdir && cd /tmp/mtx/hookdir && rm -rf .hch; mkdir -p .hch
cat > .hch/settings.json <<'EOF'
{"hooks":{"PreToolUse:bash":"echo MATCHDENY always; exit 2",
          "SessionStart":"echo SESS_HELLO","SessionEnd":"echo SESS_BYE"}}
EOF
OUT=$($HCH -q -y "run the mock command" 2>&1); cd /tmp/mtx
echo "$OUT" | grep -q "MATCHDENY" && ok "H3 PreToolUse:tool matcher denies" || bad "H3: $OUT"
OUT=$(cd /tmp/mtx/hookdir && printf '/quit\n' | $HCH 2>/dev/null); cd /tmp/mtx
echo "$OUT" | grep -q "SESS_HELLO" && echo "$OUT" | grep -q "SESS_BYE" && ok "H4 SessionStart+End fire" || bad "H4: $OUT"

# ---- C. cost + T. traces ----
OUT=$(printf 'writefile cost probe\n/cost\n/quit\n' | $HCH -y 2>/dev/null)
echo "$OUT" | grep -q "est. list cost: \$0.00" && ok "C2 /cost estimates dollars" || bad "C2: $OUT"
rm -f /tmp/mtx/tr.jsonl
HCH_TRACE=/tmp/mtx/tr.jsonl $HCH -q -y "writefile trace probe" >/dev/null 2>&1
grep -q '"ev":"tool"' /tmp/mtx/tr.jsonl && grep -q '"ev":"api"' /tmp/mtx/tr.jsonl && ok "T2 HCH_TRACE jsonl flight recorder" || bad "T2 trace log"
mkdir -p webroot && printf '<html><body><h1>hi</h1><script>alert(1)</script><p>WEBMARK_OK content</p></body></html>' > webroot/page.html
( cd webroot && python3 -m http.server 8402 >/dev/null 2>&1 & echo $! > /tmp/mtx/wf.pid )
sleep 0.8
OUT=$($HCH -q -y "please webfetch now" 2>&1)
kill $(cat /tmp/mtx/wf.pid) 2>/dev/null
echo "$OUT" | grep -q "WEBMARK_OK content" && ! echo "$OUT" | grep -q "alert(1)" && ok "M5 web_fetch strips html" || bad "M5: $OUT"
rm -rf .hch
$HCH -q -y "run the mock command" >/dev/null 2>&1
SID=$(ls .hch/sessions/*.json 2>/dev/null | head -1)
[ -n "$SID" ] && grep -q "MOCK_OK. Done" "$SID" && ok "M6 session autosaved" || bad "M6"
S=$(basename "$SID" .json)
OUT=$(printf "/resume $S\n/quit\n" | $HCH 2>/dev/null)
echo "$OUT" | grep -q "resumed session $S (4 msgs)" && ok "M7 /resume restores history" || bad "M7: $OUT"
OUT=$(printf 'run the mock command\nrun the mock command\noverflowme\n/quit\n' | $HCH -q -y 2>&1)
echo "$OUT" | grep -q "recovered after compact" && echo "$OUT" | grep -q "context compacted" && ok "M8 overflow-400 -> compact -> retry" || bad "M8: $OUT"
OUT=$($HCH -y "run the mock command" 2>&1)
echo "$OUT" | grep -q "+cache r50 w70" && ok "M9 prompt-cache tokens reported" || bad "M9"
cd /tmp/mtx

# ---- N. architecture wave: hooks/perms/bg/handoff/worktree/slash/midstream ----
rm -rf hproj && mkdir hproj && cd hproj
mkdir -p .hch
cat > .hch/settings.json <<'EOF'
{"hooks":{"PreToolUse":"if [ \"$HCH_TOOL\" = bash ]; then echo HOOK_DENIED_MARK; exit 2; fi"}}
EOF
OUT=$($HCH -q -y "run the mock command" 2>&1)
echo "$OUT" | grep -q "blocked by PreToolUse hook: HOOK_DENIED_MARK" && ok "N1 PreToolUse deny" || bad "N1: $OUT"
cat > .hch/settings.json <<'EOF'
{"hooks":{"PostToolUse":"echo POST_$HCH_TOOL >> hooklog.txt","Stop":"touch STOP_MARK"}}
EOF
$HCH -q -y "run the mock command" >/dev/null 2>&1
grep -q POST_bash hooklog.txt 2>/dev/null && [ -f STOP_MARK ] && ok "N2 PostToolUse + Stop fire" || bad "N2"
rm -f .hch/settings.json hooklog.txt STOP_MARK
printf 'allow bash(*echo MOCK*)\n' > .hch/permissions
OUT=$($HCH -q "run the mock command" < /dev/null 2>&1)
echo "$OUT" | grep -q "MOCK_OK" && ok "N3 permission rule auto-allows" || bad "N3: $OUT"
rm -f .hch/permissions
OUT=$(printf 'goback please\n!sleep 0.8\n/tasks\n/quit\n' | $HCH -q -y 2>&1)
echo "$OUT" | grep -q "background task" && echo "$OUT" | grep -qE '\[(done|running)\]' \
  && grep -q BG_TASK_OK .hch/tasks/*.out 2>/dev/null && ok "N4 background task" || bad "N4: $OUT"
mkdir -p .hch/commands; printf 'check this: $ARGUMENTS\n' > .hch/commands/hicheck.md
OUT=$(printf '/hicheck WORLD42\n/quit\n' | $HCH -q -y 2>&1)
echo "$OUT" | grep -q "MOCK_OK" && ! echo "$OUT" | grep -q "unknown command" && ok "N5 custom slash command" || bad "N5: $OUT"
OUT=$(printf '/mode plan\n/execute\n/quit\n' | $HCH -q -y 2>&1)
echo "$OUT" | grep -q "switched to build" && ok "N6 plan->build handoff" || bad "N6: $OUT"
OUT=$(printf 'run the mock command\n/tokens\n/quit\n' | $HCH -q -y 2>&1)
echo "$OUT" | grep -q "context breakdown" && echo "$OUT" | grep -q "tool results" && ok "N7 token breakdown" || bad "N7"
cd /tmp/mtx

# N8: mid-stream drop -> prefill resume
cat > /tmp/mtx/partsrv2.py <<'PYEOF'
import socket
n=[0]
def cli(c):
    n[0]+=1
    b=b''
    while b'\r\n\r\n' not in b: 
        d=c.recv(65536)
        if not d: c.close(); return
        b+=d
    while b'cache_control' not in b:
        d=c.recv(65536)
        if not d: c.close(); return
        b+=d
    if n[0]==1:
        body=(b'event: content_block_start\r\ndata: {"type":"content_block_start","index":0,"content_block":{"type":"text","text":""}}\r\n\r\n'
              b'event: content_block_delta\r\ndata: {"type":"content_block_delta","index":0,"delta":{"type":"text_delta","text":"STRCONT"}}\r\n\r\n')
        c.sendall(b'HTTP/1.1 200 OK\r\ncontent-type: text/event-stream\r\ntransfer-encoding: chunked\r\n\r\n')
        import time; time.sleep(0.1)
        c.sendall(b'%x\r\n'%len(body)+body+b'\r\n')
        c.close()   # mid-stream drop
        return
    body=(b'event: content_block_start\r\ndata: {"type":"content_block_start","index":0,"content_block":{"type":"text","text":""}}\r\n\r\n'
          b'event: content_block_delta\r\ndata: {"type":"content_block_delta","index":0,"delta":{"type":"text_delta","text":"STREAM_RESUMED_OK"}}\r\n\r\n'
          b'event: content_block_stop\r\ndata: {"type":"content_block_stop","index":0}\r\n\r\n'
          b'event: message_delta\r\ndata: {"type":"message_delta","delta":{"stop_reason":"end_turn"},"usage":{"output_tokens":5}}\r\n\r\n'
          b'event: message_stop\r\ndata: {"type":"message_stop"}\r\n\r\n')
    import time
    c.sendall(b'HTTP/1.1 200 OK\r\ncontent-type: text/event-stream\r\ncontent-length: %d\r\n\r\n'%len(body)+body)
    time.sleep(0.2); c.close()
s=socket.socket(); s.setsockopt(socket.SOL_SOCKET,socket.SO_REUSEADDR,1)
s.bind(('127.0.0.1',8403)); s.listen(8)
while True:
    c,_=s.accept()
    cli(c)
PYEOF
python3 /tmp/mtx/partsrv2.py & PS=$!
sleep 0.7
OUT=$(ANTHROPIC_BASE_URL=http://127.0.0.1:8403 $HCH -y "hi" 2>&1)
echo "$OUT" | grep -q "STREAM_RESUMED_OK" && echo "$OUT" | grep -qi "resuming" && ok "N8 mid-stream resume" || bad "N8: $OUT"
kill $PS 2>/dev/null

# N9: git worktree swarm
if command -v git >/dev/null 2>&1; then
  rm -rf gitp && mkdir gitp && cd gitp
  git init -q; git config user.email t@t; git config user.name t; echo base > f.txt
  git add -A >/dev/null 2>&1; git commit -qm init >/dev/null 2>&1
  OUT=$($HCH -q swarm -n 1 "writefile now" 2>&1)
  if [ "$(cat solution.txt 2>/dev/null)" = "MOCK_OK solution" ] && \
     echo "$OUT" | grep -q "worktree sandbox" && [ "$(git worktree list 2>/dev/null | wc -l)" = 1 ]; then
     ok "N9 git worktree swarm (sandbox+apply+cleanup)"
  else bad "N9: $OUT | sol=$(cat solution.txt 2>/dev/null) | wt=$(git worktree list 2>/dev/null | wc -l)"; fi
  cd /tmp/mtx
else echo "SKIP N9 (no git)"; fi

# ---- P1: ~/.hch/config auto-loads credentials ----
rm -rf fakehome && mkdir -p fakehome/.hch
printf 'ANTHROPIC_API_KEY=mock\nANTHROPIC_BASE_URL=%s\n' "$MOCK" > fakehome/.hch/config
OUT=$(env -u ANTHROPIC_API_KEY -u ANTHROPIC_BASE_URL -u OPENAI_API_KEY HOME=/tmp/mtx/fakehome $HCH -q -y "run the mock command" 2>&1)
echo "$OUT" | grep -q "MOCK_OK" && ok "P1 ~/.hch/config loads key+base" || bad "P1: $OUT"

# ---- I. swarm: writefile + apply + test scoring ----
rm -rf swproj && mkdir swproj && cd swproj
OUT=$($HCH -q swarm -n 2 -t "grep -q MOCK_OK solution.txt" "writefile now" 2>&1)
cd /tmp/mtx
echo "$OUT" | grep -q "tests PASS" && ok "I1 swarm test scoring PASS" || bad "I1: $OUT"
[ "$(cat swproj/solution.txt 2>/dev/null)" = "MOCK_OK solution" ] && ok "I2 winner applied to cwd" || bad "I2: $(cat swproj/solution.txt 2>/dev/null)"
[ -f swproj/.hch/arena-last/s1.log ] && ok "I3 agent logs preserved" || bad "I3"
cd swproj
OUT=$($HCH -q swarm -n 2 "writefile now" 2>&1)   # no test cmd -> auto apply
[ "$(cat solution.txt 2>/dev/null)" = "MOCK_OK solution" ] && ok "I4 swarm auto-apply" || bad "I4"
cd /tmp/mtx

# ---- J. retry on 500 ----
cat > /tmp/mtx/flakyserv.py <<'PYEOF'
import json,sys
from http.server import BaseHTTPRequestHandler,HTTPServer
class H(BaseHTTPRequestHandler):
    n=0
    def log_message(self,*a): pass
    def do_POST(self):
        H.n+=1
        self.rfile.read(int(self.headers.get("content-length","0")))
        if H.n==1:
            b=b'{"type":"error","error":{"type":"overloaded_error","message":"try later"}}'
            self.send_response(500)
        else:
            b=(b'event: content_block_start\r\ndata: {"type":"content_block_start","index":0,"content_block":{"type":"text","text":""}}\r\n\r\n'
               b'event: content_block_delta\r\ndata: {"type":"content_block_delta","index":0,"delta":{"type":"text_delta","text":"FLAKY_RECOVERED"}}\r\n\r\n'
               b'event: content_block_stop\r\ndata: {"type":"content_block_stop","index":0}\r\n\r\n'
               b'event: message_delta\r\ndata: {"type":"message_delta","delta":{"stop_reason":"end_turn"},"usage":{"output_tokens":2}}\r\n\r\n'
               b'event: message_stop\r\ndata: {"type":"message_stop"}\r\n\r\n')
            self.send_response(200)
        self.send_header("content-length",str(len(b))); self.send_header("content-type","text/event-stream")
        self.end_headers(); self.wfile.write(b)
HTTPServer(("127.0.0.1",8400),H).serve_forever()
PYEOF
python3 /tmp/mtx/flakyserv.py & FP=$!
sleep 0.6
OUT=$(ANTHROPIC_BASE_URL=http://127.0.0.1:8400 $HCH -y "hi" 2>&1)
echo "$OUT" | grep -q FLAKY_RECOVERED && echo "$OUT" | grep -q "retry 1/3" && ok "J1 500 -> retry -> recovered" || bad "J1: $OUT"
kill $FP 2>/dev/null

# ---- K. cancel (SIGINT) on hanging server ----
cat > /tmp/mtx/hangserv.py <<'PYEOF'
import time
from http.server import BaseHTTPRequestHandler,HTTPServer
class H(BaseHTTPRequestHandler):
    def log_message(self,*a): pass
    def do_POST(self):
        self.rfile.read(int(self.headers.get("content-length","0")))
        time.sleep(30)
        b=b'{}';self.send_response(200);self.send_header("content-length","2");self.end_headers();self.wfile.write(b)
PYEOF
python3 -c "$(cat /tmp/mtx/hangserv.py);HTTPServer(('127.0.0.1',8401),H).serve_forever()" & HP=$!
sleep 0.6
ANTHROPIC_BASE_URL=http://127.0.0.1:8401 $HCH -y "hi" >/dev/null 2>&1 & CP=$!
sleep 1.5; kill -INT $CP 2>/dev/null; wait $CP; RC=$?
[ $RC -eq 2 ] && ok "K1 SIGINT cancels turn (rc=2)" || bad "K1 rc=$RC"
kill $HP 2>/dev/null

# ---- L. GUI ----
pkill -f 'hc[h] -q gui' 2>/dev/null; sleep 0.3
$HCH -q gui -P 8464 --no-open > /tmp/mtx/gui.log 2>&1 & GP=$!
sleep 1
T=$(grep -oP 't=\K[0-9a-f]+' /tmp/mtx/gui.log)
TK=(-H "content-type: application/json" -H "x-hch-token: $T")
[ "$(curl -s -o /dev/null -w '%{http_code}' http://127.0.0.1:8464/?t=wrong)" = 404 ] && ok "L1 page auth" || bad "L1"
curl -s "http://127.0.0.1:8464/api/status" -H "x-hch-token: $T" | grep -q '"mode":"build"' && ok "L2 status" || bad "L2"
curl -s "http://127.0.0.1:8464/api/status" -H "x-hch-token: $T" | grep -q '"sess":"' && ok "L3 status exposes session+ctx" || bad "L3"
LSESS=$(curl -s "http://127.0.0.1:8464/api/sessions" -H "x-hch-token: $T")
echo "$LSESS" | grep -q '"sessions":\["' && ok "L4 sessions list" || bad "L4: $LSESS"
SID1=$(echo "$LSESS" | grep -oP '"sessions":\["\K[^"]+')
OUT=$(curl -s -X POST "http://127.0.0.1:8464/api/resume" "${TK[@]}" -d "{\"id\":\"$SID1\"}")
echo "$OUT" | grep -q '"ok":true' && ok "L5 resume endpoint" || bad "L5: $OUT"
OUT=$(curl -s -X POST "http://127.0.0.1:8464/api/compact" "${TK[@]}" -d '{}')
echo "$OUT" | grep -q '"ok":true' && ok "L6 compact endpoint" || bad "L6: $OUT"
curl -s -X POST "http://127.0.0.1:8464/api/mode" "${TK[@]}" -d '{"web_auto":false}' >/dev/null
curl -sN -X POST "http://127.0.0.1:8464/api/turn" "${TK[@]}" -d '{"text":"run the mock command"}' -o /tmp/mtx/g1.ndjson &
TP=$!; sleep 1.2
grep -q '"type":"ask"' /tmp/mtx/g1.ndjson && ok "L7 approval event" || bad "L7 $(cat /tmp/mtx/g1.ndjson 2>/dev/null | head -c 100)"
OUT=$(curl -s -X POST "http://127.0.0.1:8464/api/turn" "${TK[@]}" -d '{"text":"concurrent"}')
echo "$OUT" | grep -q busy && ok "L8 busy-lock 409" || bad "L8: $OUT"
curl -s -X POST "http://127.0.0.1:8464/api/answer" "${TK[@]}" -d '{"yes":true}' >/dev/null
wait $TP
grep -q '"type":"done","rc":0' /tmp/mtx/g1.ndjson && ok "L9 turn completes after approve" || bad "L9"
kill $GP 2>/dev/null

# ---- F. helper tools ----
TL=$(printf '/tools\n/quit\n' | $HCH 2>/dev/null)
echo "$TL" | grep -q 'calc' && echo "$TL" | grep -q 'json_query' && echo "$TL" | grep -q 'datetime' && echo "$TL" | grep -q ' hash' && echo "$TL" | grep -q 'tree' && echo "$TL" | grep -q 'agent' && echo "$TL" | grep -q 'memory_write' && ok "F1 /tools lists all 16 tools" || bad "F1: $(echo "$TL" | tail -3)"
$HCH --selftest 2>&1 | grep -q 'PASS calc precedence' && ok "F2 helper-tool selftests present" || bad "F2"
printf '!echo M42_PASSTHRU\n/quit\n' | $HCH 2>/dev/null | grep -q 'M42_PASSTHRU' && ok "F3 bang passthrough" || bad "F3"
OUT=$(HCH_BUDGET=0.0000001 $HCH -q -y "run the mock command" 2>&1)
echo "$OUT" | grep -qi 'budget' && ok "F4 budget guard stops runaway spend" || bad "F4: $(echo "$OUT" | tail -2)"
(cd /tmp/mtx && $HCH in 1s "run the mock command" >/dev/null 2>&1)
sleep 5
grep -q MOCK_OK /tmp/mtx/.hch/tasks/at-*.out 2>/dev/null && ok "F5 scheduled detached run" || bad "F5: $(ls /tmp/mtx/.hch/tasks/ 2>/dev/null)"
$HCH gui --host 0.0.0.0 -P 8466 --no-open >/tmp/mtx/host.log 2>&1 & HP2=$!
sleep 1
[ "$(curl -s -o /dev/null -w '%{http_code}' http://127.0.0.1:8466/?t=wrong)" = 404 ] && grep -q 'reachable' /tmp/mtx/host.log && ok "F6 gui --host binds + warns" || bad "F6: $(head -3 /tmp/mtx/host.log)"
kill $HP2 2>/dev/null

kill $MP 2>/dev/null; wait 2>/dev/null
echo "=== RESULT: $PP passed, $FF failed ==="
exit $([[ $FF -eq 0 ]] && echo 0 || echo 1)
