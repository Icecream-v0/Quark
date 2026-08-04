# hch — what you can do with it
### (the consumer tour: your side of the screen, not the engineer's)

Everything below is from **your** point of view: what you type, what happens, what you get back.
The terminal transcripts are **real captured output** from hch 0.5.0 (a stand-in model answers in
this sandbox; with your API key the same machinery answers for real).

---

## 1. The 60-second version

```sh
sh install.sh        # one line. puts `hch` on your PATH
hch                  # first launch ever: asks you to paste one API key (saved, never again)
```

From then on, your relationship with hch is exactly this:

> **You type what you want in plain English. Everything else happens behind the screen.**

That's the whole product idea. No commands to memorize. The slash-commands in this document are
seasoning, not the meal — you can use hch for months without typing a single one.

---

## 2. Your everyday superpowers

### 🛠️ "Build it for me"
You say: *"write a python script that renames every photo in this folder by date taken"*
hch picks the tools, writes the file, shows you each step as a small card:

```
╭ write_file {"path": "solution.txt", ...}
╶ write_file
wrote 17 bytes to solution.txt
╴
Done! [TASK_COMPLETE]
[tokens ↑200 ↓18 +cache r50 w70 · build mode]
```
The little `[tokens …]` ticker after every answer is your speedometer + wallet meter: how much
went up, how much came down, how much the cache saved you.

* Real proof from this repo: we asked hch to **make a PowerPoint**, it wrote
  `examples/ppt/make_ppt.py` → produced a 6-slide `deck.pptx`. You can too.

### 🔧 "Fix it" and "it can run things"
It doesn't just write code — it runs commands, sees the error, fixes itself, tries again.
Long jobs (a server, a big test suite) go to the **background**: it keeps chatting while the job
runs, and you check in with `/tasks`.

### 🔍 "Explain this to me" — three ways to work, like gears on a bike

| Gear | What it's for | What it touches |
|---|---|---|
| **ask** | "explain this function", "why is my build failing?" | looks, never modifies |
| **plan** | "how would you add login to this app?" → get a plan, review it | looks + plans, writes nothing |
| **build** | "do it" | full hands: writes files, runs commands |

You never read a manual for these: `/mode` (or Shift+Tab-like cycling) flips gears, the prompt
changes color, and the words *"…build mode"* ride along in the ticker so you always know
which gear you're in. Made a plan and like it? One word — `/execute` — and hch shifts to
build and carries it out.

### ⚡ "Keep going until it's done" — autopilot
Say `/auto` once. hch stops asking permission for each little step and works the job until it
declares `[TASK_COMPLETE]`. You watch the cards scroll by with your coffee. (Turn it off any time.)

### 🐝 "Don't settle for the first answer" — the swarm
```
/swarm 8 write the fastest fizzbuzz you can
```
Eight copies of hch work on the problem **in separate sandboxes at the same time**
(in `git worktrees` when possible — your real files are never at risk), each is scored
(did it exit cleanly? did your tests pass?), and the **winner's solution is applied** to your
project. Set your own judge: `/swarm-test make test`.
You assembled a pit crew while typing one line.

### 🌐 "Look it up for me"
hch can fetch web pages (docs, error messages, release notes) and read them into the session.
You just paste a URL or say "check the docs for X".

### 🧠 It remembers your project
Drop a `CLAUDE.md` or `HCH.md` in your folder ("we use tabs, we deploy on Fridays, never touch
`legacy.sql`") and hch reads it **every session, automatically**. You can also load reusable
**skills** (`/skill load ponytail`) — think of them as personality/expertise packs.

### 💾 You can never lose your place
Every turn is auto-saved. Close the window, go to lunch, reboot — then:

```sh
hch -c            # come back to your most recent session, full memory intact
hch --resume ID   # or pick an older one;  /resume lists them inside the app
```

### 💰 It guards your wallet (the boring superpowers that matter most)
AI bills are made of tokens. hch is obsessed with not wasting them, and it's all automatic:

* **Prompt caching** — re-reading your conversation is up to ~90% cheaper; ticker shows `+cache r50 w70`.
* **Microcompact** — that 10,000-line build log from 20 minutes ago? hch quietly swaps old tool
  output for a one-line tombstone in future requests. The model can re-fetch if needed; you stop paying for history.
* **Auto-compact** — approaching the context limit, hch asks the model to summarize the session
  and carries on with the summary. Long jobs don't die of a full brain.
* **`/tokens`** — X-ray of where your budget is going, by category.

```
context breakdown (est tokens)
  user text    ~120
  assistant    ~310
  tool args    ~85
  tool results ~1410 (6 blocks)
```

### 🛡️ It can't hurt your stuff (unless you tell it to)
* Every file-write, edit, or command pops an **approve/deny card**. `a` = always allow this kind — your
  "always" choices are **saved to disk** (`.hch/permissions`), so you're asked once per thing, ever.
* **Hooks** for control freaks: `.hch/settings.json` can run any shell script before/after a tool
  ("deny any bash containing `rm -rf /`") or when the agent stops.
* The sandboxed swarm means even 8 parallel agents experiment *next to* your files, not on them.

### 🖥️ Prefer a browser? There's a GUI.
```sh
hch --gui        # opens a dark, minimal chat page at a local URL with a secret token
```
Same engine, same savings, markdown-rendered answers, context meter, session picker,
mode pills, swarm button. It runs on your machine; nothing leaves except your API calls.

### 🎒 Skills — a whole wardrobe, plus a store
A **skill** is a plain markdown note that turns hch into a specialist while it's loaded.
No plugins, no code: if you can write a sticky note, you can write a skill.

**You get 17 on day one** — `sh install.sh` pre-installs them all (each < 300 tokens,
so they stay cheap to carry):

| Skill | Put hch into… |
|---|---|
| `ponytail` | lazy-senior-dev mode (reuse first, minimum code) — bundled philosophy |
| `ppt-designer` | builds beautiful 16:9 decks with python-pptx |
| `code-review` | senior reviewer: findings by severity, file:line fixes |
| `bug-hunter` | reproduce → isolate → fix → prove → regression test |
| `test-writer` | meaningful tests in your project's own framework |
| `explain` | patient teacher, zero jargon, one analogy per concept |
| `git-helper` | clean commits; dangerous git ops need your exact words |
| `docs-writer` | docs people actually read (60-second win up top) |
| `sql-careful` | nothing destructive without SELECT-proof + backup + your OK |
| `web-researcher` | primary sources, 2+ sources compared, URLs cited |
| `data-cleaner` | cleans CSV/JSON; the original file is sacred |
| `shell-wizard` | explained one-liners over scripts |
| `security-audit` | finds secrets, injection, traversal — rated + fixed |
| `api-builder` | boring, predictable REST conventions |
| `hindi` | all explanations in Hindi, code stays English |

**The store — real captured session:**

```
$ hch
available: ponytail api-builder bug-hunter code-review data-cleaner docs-writer
           explain git-helper hindi ppt-designer security-audit shell-wizard
           sql-careful test-writer web-researcher

> /skill get https://mysite.dev/awesome.md      ← install from ANY web URL
fetching https://mysite.dev/awesome.md …
installed skill: awesome  (use: /skill load awesome)

> /skill load awesome          ← switch it on        > /skill rm awesome   ← delete it
skill loaded: awesome                              removed skill: awesome
> /skill unload                ← switch it off       (removing an active skill auto-unloads it)
```

**Your own skill shop by name:** add lines to `~/.hch/skills.index` —
`NAME  https://url/NAME.md` — then `/skill hub` browses the shelf and `/skill get NAME`
installs by name. Share your index with friends; make a team one at `.hch/skills.index`
inside a project. Skills you write yourself: just drop a `.md` in `.hch/skills/`
(this project) or `~/.hch/skills/` (everywhere).

Safety: names are sanitized (no `../` tricks), downloads are capped and refuse binaries,
404s install nothing. Verified by unit tests + matrix checks S1–S4.

### 🧩 Make it yours
* **Custom commands:** drop `.hch/commands/deploy.md` → typing `/deploy friday` runs your playbook,
  with `friday` substituted in. Infinite aliases, zero config files.
* **Two providers:** Anthropic or any OpenAI-compatible endpoint — `/provider`, `/model`, one env var
  to point at a local model server.
* **Tiny & instant:** 7.9 MB single file, ~4.7 MB of RAM idle, opens in ~1.5 ms. It feels like
  `ls`, not like an IDE starting up. Old laptop, cheap VPS, Raspberry Pi — fine.

---

## 3. What a dashboard glance tells you (`/status`)

```
provider    anthropic
model       claude-sonnet-5
mode        build
tools       on (mode-gated)
cache       on          microcmpct  on
context     ~8200 / 200000 tokens (4%)
session     5e5517-93de · ↑1200 ↓4300 tokens
memory      8.9 MB RSS
```
One screen: who am I talking to, which gear am I in, how full is the brain, what did I spend,
how light is the app. Everything a consumer wonders, answered.

---

## 3.5 New in 0.6.0 — the "everything else" drop

### 🔌 MCP connector — plug in any tool server
hch speaks **Model Context Protocol** (stdio JSON-RPC). Point it at a server and its tools
appear in hch as if built in — the agent discovers and calls them itself:

```json
// .hch/mcp.json  (same format as Claude Code — copy-paste server configs)
{"mcpServers":{"filesystem":{"command":"npx","args":["-y","@modelcontextprotocol/server-filesystem","."]}}}
```
Or one command: `/mcp add fs npx -y @modelcontextprotocol/server-filesystem .`
Servers auto-start on launch, tools show as `mcp__fs__read_file`, `/mcp` lists them,
`/mcp rm fs` stops and forgets. Project-local (`.hch/mcp.json`) or personal (`~/.hch/mcp.json`).
Plan mode gates them like any write tool.

### 👁️ Vision — show it pictures
```sh
hch -i screenshot.png "what's wrong with this page?"
hch -i diagram.jpg -i table.png "turn this diagram into code"
> /image photo.png        ← mid-session, from the REPL
```
PNG/JPG/GIF/WebP, up to 8 per turn, auto-detected type. Images travel with the **next turn
only** — they're never saved into sessions and never re-billed.

### 🔎 web_search tool — real search, zero keys
The agent can now *search* (DuckDuckGo, no API key needed) and then `web_fetch` the best
result to read it. In plan mode too (it's read-only). You say "find the latest X docs" and
it searches, opens, and summarizes with URLs.

### 💵 /cost — the wallet meter
```
session tokens: ↑12400 in · ↓3100 out · cache r56000 w2200
est. list cost: $0.0871  (cache read saved you ~$0.15 vs full price)
```
Per-model price table (Claude & GPT families, dated names prefix-match), session totals,
and the cache-savings line. Also in `/status` and the GUI status bar (`cost_usd`).

### 🛰️ Flight recorder — HCH_TRACE
`HCH_TRACE=run.jsonl hch …` writes one JSON line per API round and every tool call:
timestamps, tokens, cache hits, tool names, error flags. Debug, audit, or cost-analyze any session.

### 🪝 Hooks, grown up
* **Per-tool matchers:** `"PreToolUse:bash"` runs only for bash; patterns are globs
  (`"PreToolUse:edit_*"`). First deny wins, reason shown to the model.
* **Session lifecycle:** `"SessionStart"` / `"SessionEnd"` hooks fire with every launch/exit;
  their output prints dimmed.

### ⌨️ TUI polish
* **Ctrl-R** — type a fragment, hit Ctrl-R, get the newest matching history entry.
* **Multi-line input** — end a line with `\` and keep typing (works pasted or piped too).
* Plain `quit`/`exit` just quits (never billed to the model).

### 🎬 Diff view everywhere — edit results show their own patch
Every successful `edit_file` now answers with a compact `--- before / +++ after` preview,
visible in the TUI card, the GUI message, and `/save` transcripts.

### 🐝 Swarm with specialist angles
`/swarm 4 …` agents no longer attempt identical solutions: each is assigned an angle
(speed / clarity / minimal diff / robustness+tests) — a pit crew with real diversity.

### 🔄 CI recipe
`.github/workflows/ci.yml` included: build → 97 unit tests → ASAN sweep → 63-check matrix → perf budget.

## 4. The honest engineering notes (not "can't" — just scope)

* **Windows:** runs today in WSL (one command). A native `.exe` port is the one remaining
  platform gap — everything else on this page works everywhere else.
* GUI runs one conversation at a time per port (start a second instance for a second one —
  deliberate trade-off to keep the server ~200 lines).
* `/cost` figures are list-price *estimates*; your plan's actual pricing wins.
* MCP uses stdio servers (the common kind); remote HTTP MCP servers are behind stdio bridges.

---

## 5. The entire "cheat sheet" a beginner needs

| You want… | You type |
|---|---|
| anything built / fixed / explained | just say it in English |
| stop hch | `quit` ← (plain word, works — we fixed this after watching real sessions) |
| change gear (ask/plan/build) | `/mode` |
| autopilot on/off | `/auto` |
| parallel solve, keep best | `/swarm 8 <task>` |
| continue where you left off | quit, then `hch -c` |
| see the wallet | `/tokens` |
| everything else possible | `/help` |

That's nine lines. The other ~20 commands are there when you grow into them — `/todos`,
`/tasks`, `/compact`, `/memory`, `/skill`, `/save`, `/resume` — but **nothing above this line
requires them.**

---

## 6. New in 0.7.0 — exact tools & the Windows drop

### 🧮 `calc` — arithmetic that can't go sideways
The agent now does math with a real expression evaluator — `+ - * / % ^`, parentheses,
`sqrt abs floor ceil round ln log exp sin cos tan`, constants `pi` and `e` — instead of
asking a shell to do it. Exact, deterministic, and injection-proof: `echo hi; rm -rf /`
evaluates to nothing but an error.

### 🕐 `datetime`, #️⃣ `hash`, 🪄 `json_query`
Timestamps in any `±HH:MM` offset for changelogs and log files; SHA-256 digests for
verifying downloads, cache keys and dedupe (implementation verified against the published
FIPS test vectors); and a tiny jq (`a.b[0].c`) for picking values out of JSON the agent
fetches or reads. All four new tools are read-only, so they work even in **plan** mode.

### 🪟 Native Windows
The last platform gap closed: same `hch.c`, zero `fork()` anywhere, hch's own
glob/fnmatch engines, a `port_spawn` primitive that maps to `CreateProcess`, and a
`make windows` target + `docs/BUILD-WINDOWS.md`. Everything above works on Windows in v1
except the browser GUI (queued for winsock v2; the TUI there is the full experience).

---

## 7. New in 0.8.0 — trust, muscle, and "run it without my laptop"

### ↩️ `/undo` — the trust button
Every file the agent writes or edits is snapshotted *first*. Don't like the change?
`/undo` puts it back (`/undo 3` rolls back three). Agent-created files are cleanly
deleted. Suddenly "let the agent try" costs nothing.

### 📎 `@file`, ❗ `!cmd`, ✨ real markdown, 📊 `/stats`
Type `@src/main.c explain this` — the file rides along with your message.
Type `!cargo build` — runs in your shell directly, no model tokens. Answers now
stream with **bold**, `code` and # headers rendered for humans. `/stats` shows
what the session has been doing: turns, per-tool usage, tokens, spend, uptime.

### 💸 Budget guard + 🔔 done-bell
`HCH_BUDGET=0.50 hch` — hard stop at half a dollar, whatever happens.
`HCH_BELL=1` — a bell rings when a long run finishes, so you can alt-tab away.

### 🤖 `agent` tool, 🧠 `memory_write`, 🌳 `tree`
The agent can now delegate a scoped subtask to a fresh-context child hch
(depth-capped, timeout-capped), store durable facts for future sessions, and see
your repo's shape in one call instead of thirty globs.

### ⏰ `hch in 10m "…"` and 🌐 running online
Detached scheduled runs wake up and work while you're elsewhere — and with
`hch gui --host 0.0.0.0` plus the new **docs/RUN-ONLINE.md** guide, hch runs
free in GitHub Codespaces / Gitpod / Google Cloud Shell / any VPS / Docker,
all from a browser tab. No laptop required.

📋 **Full emoji catalog + the honest head-to-head against Claude Code, Codex CLI,
Gemini CLI, Aider and OpenHands → [FEATURES.md](FEATURES.md).**
