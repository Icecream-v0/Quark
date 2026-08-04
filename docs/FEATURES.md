# hch — every feature, with emojis 🗒️

**Version 0.8.0** · one static C11 binary · 8.0 MB on disk · 4.8 MB idle RAM · 1.4 ms cold start
*(all numbers measured by `make bench` on the shipping static build)*

> How to read this: 🎯 core promise · 🎮 something you touch daily · ⚙️ engine room
> (works silently behind the scenes) · 🧪 a proof point (named in `tests/`).

---

## 🎯 The four headline numbers

| | feature | measured |
|---|---|---|
| 🪶 | **Low memory** | **4.9 MB idle RSS** — the whole agent, model stream included |
| 🚀 | **Fast start** | **1.4 ms** cold start (200-run average) — opens before your finger lifts |
| 📦 | **All in one** | **one 7.9 MB static binary** — no runtime, no node, no python, no `npm install`, ever |
| 🔌 | **Self-sufficient** | only runtime dep is **libc** — curl+OpenSSL+regex/glob/fnmatch all inside |

## 🎮 Talk to it — the everyday surface

| | feature | what it does |
|---|---|---|
| 🗣️ | **Plain English in, work out** | no commands to learn; you type, everything else happens behind the scenes |
| ⌨️ | **Terminal agent (TUI)** | streaming answers, colors, mode shown in the prompt |
| 🕸️ | **Browser GUI** (`hch gui`) | web app embedded *in the binary*, token-auth'd, streams live over NDJSON, session switcher, 🗜 compact button, markdown rendering, context % meter |
| 🖥️ | **One binary, three surfaces** | TUI ⟷ GUI ⟷ headless (`hch "task"`) all share the same agent engine |
| ❓ | **Ask-once approvals** | destructive actions ask `y/n/a`; `a` = remembered forever in `.hch/permissions` |
| 🔓 | **YOLO / auto-yes** | `-y`, `/yolo`, or per-tool permanent allow — your call, your risk knob |
| 📜 | **Line editor + history** | ↑/↓ history, ctrl-a/e/k/u/w, persistent `~/.hch_history` (Windows: cooked mode v1) |
| 🌈 | **Beginner-friendly everything** | first-run asks for the key ONCE, plain-language errors, `docs/beginner-ppt.md` walkthrough |

## 🧭 Modes — the gears

| | mode | tools allowed |
|---|---|---|
| 🟢 | **ask** | none — pure conversation/reasoning, zero side effects |
| 🔵 | **plan** | read-only: `read_file`, `grep`, `glob`, `todo_write`, `web_*`, `calc`, `datetime`, `hash`, `json_query` |
| 🔴 | **build** | everything — files, shell, tasks |
| ⚡ | **auto** (`-a` / `/auto`) | approves read-only tools and keeps looping until it verifies done (`[TASK_COMPLETE]`, up to 12 continuations) — "type once, walk away" |
| 🐝 | **swarm** (`hch swarm -n N`) | N independent agents in N sandbox copies, best answer auto-applied (0.7.0: agents are re-execs of the same binary — no `fork()` left anywhere) |
| 🧪 | **swarm -t "make test"** | picks the winner by *your* verification command, not vibes |
| 🪟 | **worktree mode** (`--worktree`) | agents edits land in an isolated git worktree, never your checkout |

## 🧰 The 16 built-in tools (+∞ via MCP)

| | tool | job |
|---|---|---|
| 📖 | **read_file** | numbered, paged (offset/limit), 64KB cap |
| ✏️ | **edit_file** | exact-match replace, multi-occurrence safety, atomic `edits[]` multi-edit |
| 📝 | **write_file** | creates parents, full-file writes |
| 💻 | **bash** | timeout-capped, output-capped, `run_in_background` with task files in `.hch/tasks/` |
| 🗂️ | **glob** | our own engine: `**`, `?`, `[set]`, `{a,b}`, `~/` — same code on every OS |
| 🔎 | **grep** | POSIX ERE, recursive, `include` filter, skip-vendor rules, case-insensitive opt |
| ✅ | **todo_write** | session checklist `[x]/[>]/[ ]`, the agent's own plan tracker |
| 🌍 | **web_fetch** | http(s) → readable text, scripts/styles stripped, 32KB cap |
| 🔍 | **web_search** | DuckDuckGo, zero API keys, redirect-unwrap parser |
| 🧮 | **calc** *(new 0.7.0)* | real math evaluator — `+ - * / % ^`, parens, `sqrt abs floor ceil round ln log exp sin cos tan`, constants `pi e` — **never touches a shell**, so the arithmetic is exact and injection-proof |
| 🕐 | **datetime** *(new 0.7.0)* | now in `local` / `utc` / any `±HH:MM` offset, strftime formats, optional unix epoch |
| #️⃣ | **hash** *(new 0.7.0)* | SHA-256 of a file or a string — vendored FIPS 180-4 implementation, verified against published test vectors |
| 🪄 | **json_query** *(0.7.0)* | tiny jq — `a.b[0].c` paths over JSON text or files, strings come back unquoted |
| 🌳 | **tree** *(0.8.0)* | repo shape at a glance — one call instead of thirty globs; skips .git/node_modules/vendor dirs |
| 🧠 | **memory_write** *(0.8.0)* | the agent stores durable facts across sessions (project or global memory.md), loaded into every future prompt |
| 🤖 | **agent** *(0.8.0)* | spawns an independent child hch with fresh context for a scoped subtask; depth-capped, timeout-capped |
| 🔌 | **MCP client** | connect any stdio MCP server — its tools appear as `mcp__server__tool`; `/mcp add/ls/rm`, lifecycle-managed, idempotent shutdown |

## ⚙️ The engine room — behind the scenes

| | feature | why you care |
|---|---|---|
| 💾 | **Session save / resume / list** | `/save /resume ID`, auto-snapshot every turn, pick up a week later |
| 🧠 | **Project memory** | reads `CLAUDE.md` / `HCH.md` / `AGENTS.md` walking up the tree + `.hch/memory.md`; `/memory` to view |
| 📦 | **Prompt caching** (Anthropic) | system+memory cached across turns; `--no-cache` to disable |
| ✂️ | **Compaction** | `/compact`, and auto-compact when context fills; `/micro` for the byte-counted variant |
| 💵 | **Cost meter** (`/cost`) | per-model price table (dated, prefix-matched), session spend estimate, `/tokens` for raw counts |
| 🛰️ | **Flight recorder** | `HCH_TRACE=1` logs every API call + tool run as JSONL to `.hch/trace.jsonl` |
| 👁️ | **Vision** (`/image`) | images become proper base64 vision blocks; signature sniffing (PNG/JPEG/GIF/WEBP/BMP) rejects junk |
| 🪝 | **Hooks** | `~/.hch/hooks.json`: SessionStart/SessionEnd, PreToolUse/PostToolUse with per-tool glob matchers; a hook can *veto* a tool call (exit 2) |
| 🏷️ | **Self-modification aware** | it can edit & rebuild *itself* — the repo's own tests are in its wheelhouse |
| 🧬 | **Provider-agnostic** | Anthropic Messages API **and** OpenAI-compatible endpoints (any base URL — proxies, local models, etc.) |
| 🔑 | **Config layering** | flags > env > `~/.hch/config` (chmod 600) |
| 🚦 | **Safety rails** | tool output caps (48KB), read caps, glob caps, grep caps, timeouts everywhere, PATH-relative sandboxing rules |
| ↩️ | **/undo** *(0.8.0)* | every agent write/edit snapshots the file first — `/undo [N]` rolls back (restores old content, deletes agent-created files) |
| 💸 | **Budget guard** *(0.8.0)* | `HCH_BUDGET=$` hard-stops the run when session spend crosses your cap |
| 📎 | **@file mentions** *(0.8.0)* | `@path` in any prompt inlines the file as a `<file>` context block — emails like a@b.com untouched |
| ❗ | **!cmd passthrough** *(0.8.0)* | run shell directly from the prompt, zero model tokens |
| ✨ | **Markdown TUI renderer** *(0.8.0)* | streaming **bold**, `code`, # headers — state survives chunk splits; HCH_NOMD=1 off |
| 📊 | **/stats** *(0.8.0)* | turns, per-tool call counts, tokens, spend, uptime |
| ⏰ | **Scheduled runs** *(0.8.0)* | `hch in 10m "run the tests"` — detached child wakes and works (`.hch/tasks/`) |
| 🏠 | **Local-model wizard** *(0.8.0)* | first-run option 3: Ollama/LM Studio/llama.cpp, no key; `HCH_PROVIDER` env |
| 🌐 | **GUI --host** *(0.8.0)* | bind 0.0.0.0 for online/LAN use with a loud warning — see docs/RUN-ONLINE.md |
| 🧊 | **Crash hygiene** | `malloc_trim` on clear, atomic session writes (tmp + `port_rename`), EINTR-tolerant reads |
| 🪟 | **Native Windows port** *(new 0.7.0)* | same `hch.c` compiles for Windows through `win32/compat.c` + `win32/portfs.c`: own glob/fnmatch engine (replacing POSIX `glob.h`/`fnmatch.h`), `port_spawn` process primitive (every `fork()` is gone), CreateProcess shims, shell quoting, `port_home`, atomic rename that matches POSIX semantics. GUI stubbed v1 (TUI is full) — see `docs/BUILD-WINDOWS.md` |

## 🎒 Skills — 17 bundled, ∞ in the store

`/skill list` · `/skill load NAME` · `/skill get NAME-or-URL` (install straight from the web) · `/skill rm NAME`

| | | |
|---|---|---|
| 🔍 code-review | 🧪 test-writer | 🛡️ security-audit |
| 📝 docs-writer | 💡 explain | 🐛 bug-hunter |
| 🌱 git-helper | 💻 shell-wizard | 🐴 ponytail (the doctrine) |
| 🧹 data-cleaner | 🏗️ api-builder | 📊 ppt-designer |
| 🗄️ sql-careful | 🇮🇳 hindi | 🌐 web-researcher |
| 📌 **todo-scanner** *(new)* | 🧭 **refactor-planner** *(new)* | |

## 🧪 Proof points (all green as of v0.7.0)

| suite | count | what it covers |
|---|---|---|
| `--selftest` | **143/143** | JSON parser, SSE, both provider wire formats, diff/edit engine, sandbox calc, glob/fnmatch engine, DDG parser, price table, image sniffing, hooks, MCP wire, swarm prep, **new: sha256 vectors, calc, json_query, datetime** |
| `tests/matrix.sh` | **69/69** | end-to-end against a mock model: modes, planning, approvals, hooks veto, MCP server, GUI endpoints, swarm+worktree, image flow, search flow, cost, trace, background tasks, resume |
| ASAN+UBSAN | **0 issues** | full selftest under `-fsanitize=address,undefined` |
| compiler | **0 warnings** | `-std=c11 -Wall -Wextra` on every build |

---

## ⚖️ hch vs the other AI coding agents (honest version)

Measured where measurable; "—" = not advertised/comparable. Runtimes measured on this machine from a cold shell.

| Capability | **hch 0.7.0** | Claude Code | Codex CLI | Gemini CLI | Aider | OpenHands |
|---|---|---|---|---|---|---|
| Language / runtime | 🎯 one C binary | Node (bundled) | Node/Rust | Node | Python | Python+Docker |
| Install size | **7.9 MB** | ~50–150 MB unpacked | ~30–80 MB | ~30–80 MB | ~100 MB+ w/ deps | GBs w/ images |
| Idle RSS | **4.9 MB** | ~200–400 MB | ~100–300 MB | ~100–300 MB | ~70–150 MB | much more |
| Cold start | **1.4 ms** | ~0.5–2 s | ~0.3–1 s | ~0.3–1 s | ~0.3–0.8 s | seconds |
| Static single-file install | ✅ | ❌ (npm) | ❌ | ❌ | ❌ (pip) | ❌ |
| File edit / read / run tools | ✅ | ✅ | ✅ | ✅ | ✅ | ✅ |
| Own safe tools (`calc`, `hash`, `json_query`, `datetime`, `tree`) | ✅ | partial (bash it) | bash it | partial | ❌ | partial |
| Web fetch + search without keys | ✅ | ✅ (fetch) / search varies | ⚠️ | ✅ (Google-backed) | ❌ | ⚠️ |
| Modes (ask/plan/build) | ✅ 3 gears | plan mode | sandbox modes | similar | chat/code modes | similar |
| Autopilot loop | ✅ `-a` verified finish | ✅ (agentic) | ✅ | ✅ | partial | ✅ |
| Multi-agent swarm | ✅ N-way + test-picked winner | ⚠️ subagents/tasks | ❌ | ❌ | ❌ | ⚠️ delegation |
| MCP client | ✅ stdio | ✅ broad | ✅ | ✅ | ⚠️ | ✅ |
| Skills / persona packs | ✅ 17 + web store | ✅ (CLAUDE.md, skills) | ✅ AGENTS.md | ✅ GEMINI.md | ✅ conventions | ✅ microagents |
| GUI | ✅ embedded web UI | ⚠️ (IDE integ.) | ⚠️ (IDE/Cloud) | ❌ | ✅ web UI opt | ✅ web UI |
| Vision | ✅ | ✅ | ✅ | ✅ | ⚠️ | ✅ |
| Hooks | ✅ pre/post/session | ✅ | ⚠️ | ⚠️ | ⚠️ | ⚠️ |
| Offline mock/test suite | ✅ 123+65 checks | n/a | some | some | some | some |
| Undo/rollback + budget cap | ✅ (/undo, HCH_BUDGET) | ⚠️ checkpoints | ⚠️ | ⚠️ | ❌ | ❌ |
| Scheduled + offline runs | ✅ hch in N task · local-model wizard | ⚠️ GH actions | ⚠️ | ❌ | cron it yourself | ⚠️ |
| Windows | ✅ native port (0.7.0*, GUI v2) | ✅ native | ✅ | ✅ | ✅ | ⚠️ WSL path |
| Model freedom | Anthropic + any OpenAI-compatible | Anthropic-first | OpenAI-first | Google-first | very broad ✅ | broad ✅ |
| Feature breadth/maturity | catching up | the reference | strong | strong | strong editing UX | full platform |

### Read the table like an engineer, not a fan
- **Where hch wins:** size/speed/memory by *orders of magnitude*; static zero-dep installs (CI runners, containers, old laptops, air-gapped boxes); every feature is grep-able in one C file; verified arithmetic/hash/JSON tooling (no shell quoting roulette); the whole test posture is visible.
- **Where the incumbents still win:** model-tuning and agent-loop polish (Claude Code is the reference for a reason), ecosystem breadth (Codex/Gemini plug into their clouds; Aider's git-native editing UX is deeper; OpenHands is a whole platform), MCP coverage of exotic transports, Windows GUI (hch v1 stubs it), and years of edge-case scar tissue.
- **Not comparable on purpose:** "smarts" — the agent loop quality is mostly the model's; hch's job is to be the fastest, smallest, most auditable harness around any model. That part is measurable, and the numbers are above.
- \* **Windows honesty note:** the port is source-complete and every shared code path is exercised by the POSIX test suites (123 selftests + 65 matrix checks run on the same logic the Windows build compiles). The first `.exe` differs in exactly three documented ways (no `--gui`, `\` line-editor is cooked, hook timeout comes from the shell). Nobody here has run it on Windows yet — `docs/BUILD-WINDOWS.md` says precisely how to build and verify it there.
