# hch testing

> UX regression log: bare `quit`/`exit` in the REPL was billed to the model as a prompt
> (wasted tokens, could trigger tools). Now exits like `/quit`. Found via live session capture
> (`docs/demo_capture.sh`). After any REPL input-handling change, re-run that script.

> 0.6.0 regression log:
> - **MCP double-shutdown**: `mcp_shutdown()` ran via `atexit` AND explicitly → double `fclose`.
>   Made idempotent (pid/rf/wfd zeroed). X3 catches it.
> - **Matcher hooks gated out**: pre-hook block was wrapped in `if (g_hook_pre)` so
>   `PreToolUse:<tool>` matchers alone never fired. Gate is now `g_hook_pre || g_npre_m`. H3 catches it.
> - **Stale-test-server 404**: leftover `http.server` on a port from an earlier run made
>   brand-new servers die silently and fetches 404. matrix now pkills test-server patterns at start.
> - mcp_rpc result-detach double-free → fixed via j_dump+jparse round-trip (X1/X2).
>
> New matrix groups in 0.6.0: X1–X3 (MCP), V1–V2 (vision), W1 (web_search),
> H3–H4 (hook matchers + session events), C2 (/cost), T2 (HCH_TRACE). 63 total.
> CI recipe: `.github/workflows/ci.yml`.

> Skill store notes: `/skill get` (direct URL + `skills.index` by-name lookup), `/skill rm`
> (auto-unloads if active), `/skill hub`. Safety invariants covered by matrix S1–S4:
> 404/binary/oversize installs nothing; names are traversal-proof (`skill_name_ok`, unit-tested);
> downloads capped at 64KB; index/project files: `.hch/skills.index`, `~/.hch/skills.index`.

## How to run everything

```sh
bash tests/matrix.sh      # builds static binary, starts mocks, runs 48 checks
./hch --selftest          # 80 offline unit tests
make bench                # startup (1.4 ms/200 runs) + idle memory (4.7 MB)
```

ASAN sweep (run after touching memory code):

```sh
cc -O1 -g -fsanitize=address -std=c11 -o /tmp/hch_asan hch.c -lcurl -lpthread
/tmp/hch_asan --selftest
```

## Matrix coverage (48 checks, all passing 2026-07-20)

| Area | Checks |
|---|---|
| Core | selftest 80/80, version, exit codes, 401 handling |
| Providers | Anthropic tool loop, OpenAI tool loop, bad-key 401 → nonzero exit + clean message |
| Modes | plan-mode blocks writes, ask-mode blocks all tools, build-mode full |
| Auto | stops on [TASK_COMPLETE] |
| TUI | all slash commands, `!shell` escape, context accumulation across turns |
| Memory | **5.7 MB RSS after 15 turns** (idle 4.7 MB) — under 10 MB budget |
| v0.4 features | project memory (CLAUDE.md), skills load/list/missing, `todo_write`, `web_fetch` HTML strip, session autosave, `/resume` restore, overflow-400 → compact → retry, prompt-cache tokens reported |
| v0.5 features | PreToolUse deny, PostToolUse + Stop hooks, permission rule auto-allow, background task + `/tasks`, custom slash command, plan→build `/execute`, `/tokens` breakdown, **mid-stream drop → prefill resume**, **git-worktree swarm** (apply + cleanup) |
| Swarm | parallel agents, write→diff→apply pipeline, test-cmd scoring (PASS bonus), logs preserved, auto-apply |
| Resilience | HTTP 500 → auto-retry → recovered; SIGINT cancels in-flight turn (rc=2) |
| GUI | page auth, status (mode, sess, ctx), sessions list, resume + compact endpoints, approval event stream → busy-lock 409 → POST /answer → turn completes |

Mock server: `mock_api.py` — Anthropic+OpenAI SSE fixtures, auth check, write_file /
todo_write / web_fetch / background-bash scenarios, non-streaming summarize (compact),
400 context-overflow fixture, cache-usage fields. Extra one-off servers in matrix:
flaky 500 server, hanging server, partial-chunk mid-stream-drop server.
Run: `python3 mock_api.py 8399`.

## Known untestable-here gaps

- Real-model behavior (no API keys in this sandbox) — mechanics are verified
  against faithful SSE fixtures; model quality comes from the provider.
- Interactive TTY behaviors are tested via pipes; raw-tty line editing is manual.

## Bugs found & fixed by this matrix (kept as regression tests)

| Bug | Symptom | Fix |
|---|---|---|
| Retry guard counted error body as streamed bytes | 5xx never retried | `stream_started` distinguishes 2xx-SSE vs error bodies |
| `free()` on string-literal/argv config strings | `/model m1` → abort() | config strings owned via `xstrdup` at startup |
| NDJSON events had no `\n` separator | web client couldn't parse | `ws_event` appends newline |
| `hch gui -P 9000` ignored port (loop broke at `gui`) | always bound 8462 | subcommand consumes its own flags |
| heap not returned to OS after turns | RSS creep | `malloc_trim(0)` per goal |
| **compact splice wired summary to freed head (UAF)** | segfault on retry after compact | `syn->next = split`, caught by ASAN |
| **unterminated sbuf used as C-string** (diff lists, ws_norm) | ASAN heap-buffer-overflow in `strstr` (swarm apply + fuzzy edit) | `sb_cstr()` at every C-string boundary |
| pre-stream retry ran before mid-stream resume | partial text retried as fresh request (dup text) | resumeable check first |
| bg task named output via `getppid()` after parent exit | wrong/missing output file | task id passed via env to the detached worker |
| glob `{a,b}` matched against strtok-mangled buffer | brace expansion never fired (0.7.0 port work) | test the original segment, not the tokenized copy |
| selftest tool denial cascade after mode tests | later tool selftests failed spuriously | restore `G.tools_on/G.mode` before tool blocks |
| compat.c missing `_POSIX_C_SOURCE`/`_GNU_SOURCE` | implicit-decl cascade on 200809L-only APIs | added feature-test macros at top |
| MSVCRT `rename` doesn't overwrite dst (POSIX does) | sessions/skills save would fail on Windows | `port_rename` (remove-then-rename on _WIN32) |
| **new tools left `*iserr` unwritten on success** (callers pass uninit `int`) | 8 flaky selftest fails with correct tool output | `*iserr = 0` at entry of t_calc/t_datetime/t_hash/t_json_query |
| `qsort(NULL, 0, …)` on empty glob result | UBSAN "null passed to nonnull param" | guard with `if (l.n > 1)` |
| **all 9 original tools left `*iserr` unwritten on success** | latent flake — old selftests passed on stack-zero luck; 0.8.0 undo tests exposed it | `*iserr = 0` at entry of every tool (now a hard convention) |
| markdown selftest produced no bytes | `g_silent=1` in selftest swallows cs_text | test toggles g_silent/g_tty around the redirect |
| wizard base-url `snprintf` truncation | -Wformat-truncation (a[2048]→base[1024]) | precision-limited `%.*s` |

## v0.8.0 coverage additions

- Selftests 123 → **143**: undo (restore pre-agent content, delete agent-created file),
  tree (lists, skips vendor dirs, graceful on missing), memory_write (persist + live
  reload into g_mem), @mentions (inline + email skip), budget_over (ample/tiny, model
  priced), agent depth guard, markdown renderer via dup2-redirected cs_text
  (bold/code/header), stats counters running.
- Matrix 65 → **69**: F1 now greps all 16 tools, F3 `!cmd` passthrough, F4
  HCH_BUDGET aborts a real run, F5 `hch in 1s` detached scheduled run produces
  MOCK_OK output, F6 `gui --host 0.0.0.0` binds + prints the exposure warning.
- ASAN+UBSAN clean; bench re-verified: 7,993,680 B binary · 1.4 ms start · **4.8 MB RSS**.
| `make` skipped static rebuild after dev build | bench measured the wrong binary (11 MB!) | `hch` target now lists sources as prerequisites |

## v0.7.0 coverage additions

- Selftests 106 → **123**: calc (precedence/pow/mod/sqrt/unary/div-0/injection), sha256
  (2 published FIPS vectors + empty-input error), json_query (nested index, unquoted
  string, bool, missing key), datetime (UTC year, `+05:30` offset label, bad zone),
  `h_gmtime` portability macro.
- Matrix 63 → **65**: F1 `/tools` enumerates all 13 tools incl. the four new ones,
  F2 helper-tool selftests present in the static binary.
- ASAN+UBSAN sweep clean on the 0.7.0 tree; static bench re-verified:
  7,973,136 B binary · 1.4 ms start · **4.9 MB RSS**.
