# hch roadmap — closing on Claude Code

Verdict snapshot (2026-07): hch has a **solid, verified core loop** and wins big on
size/speed, but is **not at feature parity** with Claude Code. This file is the
plan, ordered by value-per-effort. Effort: XS <½ day · S ~½–1 day · M 1–3 days · L 3+ days.

Development doctrine: **ponytail** (github.com/DietrichGebert/ponytail) — stop at
the first rung that solves the problem: skip → reuse → stdlib → platform → installed
dep → one line → minimum that works. Lazy, never negligent. Shipped as
`skills/ponytail.md` and baked into the default system prompt.

## Phase 1 — daily-driver parity (the 80%)

| # | Item | Status (0.4.0) |
|---|---|---|
| 1.1 | **Context auto-management** | ✅ auto-compact at 80% (`HCH_CONTEXT` override, model-aware), model-written summary splice at clean user boundaries, safe-reset fallback, `/compact`, overflow-400 → compact+retry once |
| 1.2 | **Session persistence** | ✅ autosave `.hch/sessions/<id>.json` every turn; `-c`/`--continue`, `--resume ID`, `/resume` lister; path-traversal-safe ids |
| 1.3 | **Prompt caching (Anthropic)** | ✅ ephemeral breakpoints on system + last tool + conv tail; `cache_read/creation` tokens shown; `/cache`, `--no-cache` |
| 1.4 | **Project memory** | ✅ `CLAUDE.md`/`HCH.md`/`AGENTS.md` cwd→root into system prompt; `/memory`, `/memory reload` |
| 1.5 | **TodoWrite tool** | ✅ `todo_write` (replace-list, `[x]/[>]/[ ]` render, 24 cap, plan-mode allowed, `/todos`) |
| 1.6 | **WebFetch tool** | ✅ `web_fetch`: GET w/ redirects, html→text (script/style/entities/tag-strip), 32KB cap, read-only (WebSearch later) |
| 1.7 | **Edit robustness** | ✅ whitespace-normalized fuzzy fallback + atomic `edits[]` multi-edit (all-or-nothing write) |
| 1.8 | **Skills (lite)** | ✅ `/skill load|unload|list` from `.hch/skills/` + `~/.hch/skills/`, injected into system prompt |
| 1.9 | **Mid-stream recovery** | ✅ stream-drop → resume as prefill continuation (partial text kept, no dup), 3 attempts (matrix N8) |
| 1.10 | **GUI v2** | ✅ lite: streamed markdown, ctx%+sess header, compact button, session switcher (full diff viewer still open) |

## Phase 1.5 — context & token economy (0.5.0 specials)

| Item | Status |
|---|---|
| **Microcompact** | ✅ tool results beyond the last 3 elided → 1-line tombstone in outgoing requests; `/micro` toggle, `HCH_NO_MICRO`, savings in `/status` |
| **`/tokens` breakdown** | ✅ user/assistant/tool-args/tool-results estimates + would-elide figure |
| **Hard output budgets** | ✅ bash 48KB / read 64KB / fetch 32KB everywhere |

## Phase 2 — agent architecture

| # | Item | Status |
|---|---|---|
| 2.1 | Heterogeneous swarm angles | ✅ 0.6.0: each agent gets a distinct angle (speed/clarity/min-diff/robustness) |
| 2.2 | **Worktree sandboxes** | ✅ git repos → `git worktree` sandboxes w/ probe+fallback+cleanup (matrix N9) |
| 2.3 | **Background tasks** | ✅ `bash(run_in_background=true)`, `.hch/tasks/`, `/tasks` (matrix N4) |
| 2.4 | **Plan → build handoff** | ✅ `/execute` (matrix N6) |
| 2.5 | **Hooks** | ✅ `.hch/settings.json` PreToolUse/PostToolUse/Stop; exit 2 = block; `$HCH_*` env (matrix N1/N2); + 0.6.0 per-tool globs `PreToolUse:bash` (H3) & SessionStart/End (H4) |
| 2.6 | **Permission rules** | ✅ `.hch/permissions` project+user, `allow tool` / `allow tool(glob)`; `[a]lways` persists (matrix N3) |

## Phase 3 — ecosystem

| # | Item | Status |
|---|---|---|
| 3.1 | **MCP client (stdio)** | ✅ 0.6.0: `.hch/mcp.json` (Claude-Code format), auto-handshake, tools as `mcp__srv__tool`, `/mcp add/rm/list`, plan-gated (matrix X1–X3) |
| 3.2 | **Custom slash commands** | ✅ `.hch/commands/name.md` → `/name` w/ `$ARGUMENTS` (matrix N5) |
| 3.3 | Skills | ✅ 0.4.0 + 0.6.0: 15 bundled, `/skill get URL\|NAME` web store, `/skill rm`, `/skill hub` (S1–S4) |
| 3.4 | Image input | ✅ 0.6.0: `-i/--image`, `/image`, Anthropic+OpenAI vision blocks, per-turn only (V1–V2) |
| 3.5 | WebSearch tool | ✅ 0.6.0: `web_search` (DuckDuckGo, no key; `HCH_SEARCH_URL` override; plan-allowed) (W1) |
| 3.6 | CI recipe | ✅ 0.6.0: `.github/workflows/ci.yml` (unit → ASAN → matrix → bench) |

Phase 1 hardening found by testing (fixed, now covered): compact-splice UAF,
unterminated sbuf → strstr overflows (swarm apply + fuzzy), `cache body` variants
verified for both providers.

## Phase 4 — platforms & polish

| # | Item | Status |
|---|---|---|
| 4.1 | **Native Windows port** — done in 0.7.0: every fork/glob/fnmatch/getline/HOME/popen site ported (`win32/compat.c` `port_spawn`+shims, `win32/portfs.c` own glob/fnmatch), `make windows` + `win32/fetch_pieces.sh`, `docs/BUILD-WINDOWS.md` (GUI=winsock v2, hook timeout, cooked line editor — 3 documented deltas; pending: on-hardware smoke pass) | mostly ✅ |
| 4.2 | TUI polish: ✅ `\` multiline continuation + Ctrl-R history search (0.6.0); spinner/bracketed-paste later | mostly |
| 4.3 | Usage/cost dashboard | ✅ 0.6.0: `/cost` + pricing table + `/status` + GUI `cost_usd` |
| 4.4 | JSONL trace logging | ✅ 0.6.0: `HCH_TRACE` flight recorder (matrix T2) |
| 4.5 | Provider extras: streaming usage for Anthropic input*cache reads, OpenRouter model list | S |

## Explicit non-goals (for now)

Enterprise SSO/managed-settings, IDE extensions, claude.ai web presence, plugin
marketplace, audio/video. Those are team-scale undertakings — the phases above get
hch to "honest daily alternative for individual devs" first.

## Test contract

Every phase ships with matrix additions in `tests/matrix.sh` (26 → 35 as of 0.4.0,
target 60+); `make bench` must stay ≤ 10 MB idle RSS and ≤ 5 ms cold start
(current: 4.8 MB / 1.5 ms). ASAN runs are part of the flow when touching memory
code — they caught two latent UAF classes in 0.4.0.
