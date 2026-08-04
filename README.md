# Quark (hch) — minimal AI coding agent (TUI · GUI · swarm)

One static binary. Zero dependencies beyond libc. Type things — everything else
happens behind the scenes. **That's the whole UX: you type English, it does the work.**

## Zero-to-agent in 60 seconds
![Quark](https://flow-content.google/image/d09eb985-ee6d-45d6-a74e-ec2e77c7bf60?Expires=1785863294&KeyName=labs-flow-prod-cdn-key&Signature=SkJUGr7AE3OzUHqHiFPQMenjQaE)

##Features
![Quark-Featues](https://flow-content.google/image/da6cfaab-4148-42e9-b853-975ec7837cdf?Expires=1785878545&KeyName=labs-flow-prod-cdn-key&Signature=R-TMqg6Y0L9OLpxQhMP6aUMuPNA)

```sh
sh install.sh      # builds + installs to ~/.local/bin (PREFIX=/usr/local for system-wide)
hch                # first run asks for your API key ONCE (saved to ~/.hch/config, chmod 600)
```

From then on there are no commands you need to learn: type what you want in plain
English and it reads files, writes code, runs builds/tests, and fixes itself.
Destructive tools ask `y/n/a` once; answer `a` and hch remembers that choice
forever (`.hch/permissions`). Everything else — modes, compaction, caching,
session-saving — happens silently behind the scenes.

Config priority: flags > environment > `~/.hch/config` (`KEY=VALUE` lines — same
names as the env vars below).

hch is a Claude-Code-style agent in ~5600 lines of C11: it plans, writes its own
code, edits files, runs builds/tests, searches the repo — and can even modify and
rebuild **itself**. It talks to Anthropic or any OpenAI-compatible API.

Follows the **ponytail** playbook ([DietrichGebert/ponytail](https://github.com/DietrichGebert/ponytail)):
the best code is the code you never wrote — reuse before writing, minimum that
works, never cut validation or safety. That rule is baked into the default system
prompt and shipped as a loadable skill (`skills/ponytail.md`).

## Surfaces

| Command | What you get |
|---|---|
| `hch` | **TUI** — streaming terminal agent (mode in the prompt, history, colors) |
| `hch gui` | **GUI** — opens a web app at `http://127.0.0.1:8462` (embedded in the binary, token-auth'd, streams live) |
| `hch gui -P 9000 --no-open` | GUI on a custom port without opening a browser |
| `hch "task"` | one-shot headless agent run |
| `hch swarm -n 3 "task"` | **swarm** — 3 agents in parallel sandboxes, best result auto-applied |

## Modes (`/mode` or `--mode`)

| Mode | Tools | Use |
|---|---|---|
| **ask** | none | explain, reason, plan strategy — zero side effects |
| **plan** | read-only (`read_file`,`grep`,`glob`) | deep repo research → step-by-step implementation plan |
| **build** | everything (`bash`,`write_file`,`edit_file`,+read) | actually change the world |

Plus **⚡ auto** (`-a` or `/auto`): approves tools and keeps working until it
verifiably finishes (`[TASK_COMPLETE]`), up to 12 continuations. This is the
"type once, walk away" mode.

## Swarm — multi-agent mode

```
hch swarm -n 4 -t "make test" "make the parser handle Unicode"
```

- copies your project (minus `.git`, `node_modules`, …) into `.hch/arena-last/s1…s4`
- spawns **N fully independent agents** (self re-exec, no fork anywhere), each with all tools, each in its own sandbox
- scores attempts: clean exit `+2` · tests pass `+4` · produced changes `+1`
- prints the scoreboard and **applies the winner's changed files** into your working dir
  (asks first in interactive terminals; auto elsewhere — refuses if no agent passed tests)
- full per-agent transcripts kept in `.hch/arena-last/s<N>.log` for review

In the TUI: `/swarm [N] task…`, set the test command once with `/swarm-test "make test"`.
In the GUI: the `⚇ swarm` button.

## Context & token efficiency (v0.5)

hch treats your context window as a budget and defends it automatically:

| Feature | What it does |
|---|---|
| **Prompt caching** | ephemeral breakpoints on system + tools + conv tail; `+cache r/w` in the token line (Anthropic) |
| **Auto-compact** | model-written summary of old history at ~80% of the window; `/compact`, overflow-400 → compact+retry |
| **Microcompact** | tool results older than the last 3 are replaced in outgoing requests by a 1-line tombstone (pairing intact). `/micro`, `HCH_NO_MICRO` — big silent saver on tool-heavy sessions |
| **Session caps** | every tool output is hard-capped (bash 48KB, read 64KB, fetch 32KB, head of long files) |
| **`/tokens`** | shows exactly where the context budget is going (assistant/tool-args/tool-results) |

## Architecture features (v0.5)

- **Hooks** — `.hch/settings.json`: `{"hooks":{"PreToolUse":"…","PostToolUse":"…","Stop":"…"}}`.
  Shell commands with `$HCH_TOOL`/`$HCH_ARGS`/`$HCH_RESULT`; exit 2 in PreToolUse blocks the tool.
- **Permission rules** — `.hch/permissions` (project) + `~/.hch/permissions` (user):
  `allow bash` or `allow bash(*npm install*)`. Answering `[a]lways` on an approval persists the rule.
- **Background tasks** — `bash(run_in_background=true)`: detached, output in `.hch/tasks/`, `/tasks` to inspect.
- **Plan → build handoff** — in plan mode, `/execute` switches to build and runs the plan.
- **Git-worktree swarm** — inside a git repo, swarm sandboxes are `git worktree`s (instant);
  auto-registered/unregistered, winner applied the same way. Falls back to copy-sandboxes otherwise.
- **Mid-stream resume** — a dropped connection mid-answer resumes as a prefill continuation (no duplicated text), 3 attempts.
- **Custom slash commands** — `.hch/commands/name.md` → `/name args` (`$ARGUMENTS` substituted).

## Context, sessions, memory (v0.4)

- **Auto-compact** — at ~80% of the model's context window (override with
  `HCH_CONTEXT`), the oldest half of history is summarized by the model itself into
  a synthetic message. `/compact` does it on demand; an API "prompt too long" error
  triggers compact+retry automatically. If summarization fails, history resets
  safely instead of dying.
- **Sessions** — auto-saved to `.hch/sessions/<id>.json` after every turn. Resume
  with `hch -c` / `hch --resume ID` / `/resume` in the TUI. Session id is shown in
  the TUI banner and `/status`.
- **Project memory** — `CLAUDE.md` / `HCH.md` / `AGENTS.md` (cwd and parents) are
  auto-loaded into the system prompt. `/memory` to view, `/memory reload` to refresh.
- **Skills** — drop `NAME.md` into `.hch/skills/` (project) or `~/.hch/skills/`
  (user), then `/skill load NAME`. 15 skills ship with the installer. Web store:
  `/skill get URL`, `/skill get NAME` (via `~/.hch/skills.index`), `/skill hub`, `/skill rm`.
- **MCP connector** — stdio Model Context Protocol servers from `.hch/mcp.json`
  (Claude-Code format) or `/mcp add NAME CMD [ARGS…]`; tools appear as
  `mcp__server__tool`, auto-started per launch, plan-mode gated.
- **Vision** — `hch -i img.png "…"` or `/image FILE` (png/jpg/gif/webp, ≤8 per turn;
  per-turn only — never persisted or re-billed). Works on both providers.
- **web_search tool** — key-free DuckDuckGo search (`HCH_SEARCH_URL` to override);
  read-only so plan mode can use it; pair with `web_fetch` to read results.
- **/cost + HCH_TRACE** — per-model list-price estimates with cache savings shown;
  `HCH_TRACE=file.jsonl` writes a JSONL flight recorder of every round and tool call.
- **Hooks 2.0** — per-tool globs (`"PreToolUse:bash"`) plus `SessionStart`/`SessionEnd`.
- **Prompt caching (Anthropic)** — on by default: system prompt, tool list, and the
  conversation tail get `cache_control: ephemeral` breakpoints (big cost/latency cut
  on long sessions). Token line shows `+cache r<read> w<write>`. Off with
  `--no-cache` or `/cache`.

## Performance (measured, static build, v0.8.0)

| Metric | Value |
|---|---|
| Idle RSS | **4.8 MB** (goal was <10 MB) |
| Cold start | **1.4 ms** |
| Binary | 8.0 MB, fully static (libs: only `libc`) |
| Source | `hch.c`, single file (+ `win32/` portability layer) |
| Tests | **143 built-in self tests + 69 end-to-end matrix checks, all passing, ASAN/UBSAN-clean** |

📋 **Full emoji feature catalog:** [docs/FEATURES.md](docs/FEATURES.md) — every feature, with the comparison against other AI agents.

## Build

```sh
cd hch
make            # static binary (first run vendors minimal libcurl+openssl)
make test       # 123 self tests
make bench      # startup + memory
sudo make install
make dynamic    # fast dev build (system libcurl)
make windows    # native Windows build (mingw-w64 — see docs/BUILD-WINDOWS.md)
```

## Configuration

All flags have env twins; flags win.

| Flag | Env | Default |
|---|---|---|
| `-p` provider | — (auto from which key exists) | anthropic |
| `-m` model | `ANTHROPIC_MODEL` / `OPENAI_MODEL` | `claude-sonnet-5` / `gpt-4.1-mini` |
| `-k` key | `ANTHROPIC_API_KEY` / `OPENAI_API_KEY` | — |
| `-u` base url | `ANTHROPIC_BASE_URL` / `OPENAI_BASE_URL` | official endpoints |
| `--mode` | — | build |
| `-a`/`--auto` | — | off |
| `-M` max tokens | — | 8192 |
| `-c` / `--resume ID` | — | resume session |
| `--no-cache` | — | prompt cache on |
| — | `HCH_CONTEXT` | 200000 (model-aware) |
| — | `HCH_CA_BUNDLE` | auto-detected |

OpenAI-compatible covers OpenRouter, Groq, DeepSeek, vLLM, llama.cpp, Ollama, LM Studio…
Example: `OPENAI_BASE_URL=http://localhost:8000/v1 hch -p openai -m mymodel`

## TUI reference

```
/mode [ask|plan|build]   /auto        /swarm [N] task   /swarm-test CMD
/model [ID]  /provider [P]  /system [TEXT]  /tools on|off  /yolo
/compact     /resume [ID]   /memory [reload]  /skill …   /todos   /cache
/micro  /tokens  /execute  /tasks     /mcp …  /image FILE  /cost
/clear  /save FILE  /status  /quit        !cmd → run in shell
```

Line editing: arrows, Home/End, Ctrl-A/E/K/U/W, Ctrl-R = history search,
`\` at end of line = multi-line input; history in `~/.hch_history` —
implemented in-process (no readline/ncurses).

## Tools the agent can use

`read_file` (paged, numbered) · `write_file` (mkdir -p) · `edit_file`
(exact-match + whitespace-tolerant fallback, multi-occurrence safe, atomic
`edits[]` multi-edit) · `bash` (timeout-capped, output-capped, optional
`run_in_background`) · `glob` · `grep` (POSIX ERE, recursive, skips vendor dirs)
· `todo_write` (session task list, renders `[x]/[>]/[ ]` checklist, plan-mode
allowed) · `web_fetch` (http(s) → plain text, scripts/styles stripped, 32KB cap)
· `web_search` (DuckDuckGo, no key) · `calc` (safe arithmetic, never a shell) ·
`datetime` (any fixed offset, strftime formats) · `hash` (SHA-256 of
files/text) · `json_query` (tiny jq: `a.b[0].c`) · `tree` (repo shape at a
glance, vendor dirs skipped) · `memory_write` (agent remembers facts across
sessions) · `agent` (spawns an independent child hch for a scoped subtask) —
plus anything an MCP server plugs in.

## Everyday comforts (v0.8.0)

| You do… | hch does… |
|---|---|
| `/undo` (or `/undo 3`) | **rolls back** the last N files the agent touched — every `write_file`/`edit_file` is snapshotted first (`.hch/backups/`) |
| `@src/main.c fix this` | **@file mentions** attach the file to your message inline |
| `!ls -la` | **bang passthrough** — runs in the shell directly, no model round-trip |
| `HCH_BUDGET=0.50 hch` | **budget guard** — hard-stops the session when the cost estimate crosses your cap |
| `HCH_BELL=1 hch` | **done-bell** after long runs (`HCH_BELL_AFTER=seconds`, default 30) |
| `/stats` | **session analytics** — turns, per-tool call counts, tokens, spend, uptime |
| `hch in 10m "run the tests"` | **scheduled detached run** — a child hch wakes up later and does it (output in `.hch/tasks/`) |
| just look at it | **markdown rendering** in the TUI stream — **bold**, `code`, # headers (HCH_NOMD=1 to disable) |
| (first run, press 3) | **local-model setup** — Ollama / LM Studio / llama.cpp via the OpenAI-compatible path, no API key |
| `hch gui --host 0.0.0.0` | serve the GUI to your network (token-auth'd; pair with a TLS proxy for real exposure — see docs/RUN-ONLINE.md) |

Destructive tools ask for approval `[y/n/a]` unless `-y`, `--auto`, or the GUI's
auto-approve toggle is on. Read-only tools never interrupt.

## Security notes

- GUI binds **127.0.0.1 only**, requires a per-start random token (`?t=` URL), all APIs check it.
- Swarm agents run as ordinary child processes in copied directories; nothing shared.
- The agent's `bash` runs with *your* privileges — that's the point, and why approvals exist.

## Architecture (why it's fast & tiny)

- C11, no runtime, no GC. RSS ≈ pages actually used.
- libcurl+OpenSSL statically linked with everything except HTTP/HTTPS disabled
  (dynamic linking alone cost 6.4 MB RSS in `.so` overhead).
- Own JSON parser, SSE stream pump, line editor, HTTP server, sandbox/diff engine —
  no dependencies to update, nothing to `npm install`.
- Providers normalized to one message model; one agent loop drives TUI, GUI (NDJSON
  event stream), headless, and swarm children alike.
- Threads appear only in GUI mode (one per connection); swarm/scheduled runs are detached self re-execs via `port_spawn` (CreateProcess on Windows).

## Testing without an API key

```sh
./hch --selftest                              # 143 checks
python3 mock_api.py 8399 &                    # fake Anthropic+OpenAI server
ANTHROPIC_API_KEY=x ANTHROPIC_BASE_URL=http://127.0.0.1:8399 ./hch -y "run it"
ANTHROPIC_API_KEY=x ANTHROPIC_BASE_URL=http://127.0.0.1:8399 ./hch -q swarm -n 2 "run the mock command"
bash tests/matrix.sh                          # 69 end-to-end checks (all features incl. hooks/MCP/GUI)
```

## Limitations

- GUI serves one active turn at a time (returns "busy" otherwise) — single-user tool.
- Line editor cursor math is byte-based for non-ASCII input.
- Swarm scoring is heuristic; give it `-t "make test"` for real selection power.
- MCP covers stdio servers; HTTP MCP servers work via stdio bridges (e.g. mcp-remote).
- `/cost` numbers are list-price estimates, not invoices.
- Windows (0.7.0): the whole agent is ported and the POSIX build proves the shared
  code paths — the one thing not on the first `.exe` is `--gui` (it prints a
  pointer to the TUI). See docs/BUILD-WINDOWS.md for the two v1 deltas
  (no GNU `timeout` on hooks, regex comes from a vendored musl piece).
