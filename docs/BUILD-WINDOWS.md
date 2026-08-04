# Building hch natively for Windows 🪟

Since **0.7.0**, `hch.c` is a single portable source: all platform bites go through
`win32/compat.h` (shims + `port_spawn` process primitive) and `win32/portfs.c`
(hch's own `glob`/`fnmatch` engines — Windows has neither header). There is **no
`fork()` call left anywhere** in hch, which was the whole ballgame.

## Option A — MSYS2 (recommended, boring, works)

In an **MSYS2 UCRT64** shell:

```sh
pacman -S mingw-w64-ucrt-x86_64-toolchain \
          mingw-w64-ucrt-x86_64-curl \
          mingw-w64-ucrt-x86_64-libsystre make      # libsystre: POSIX <regex.h>

git clone <repo> hch && cd hch
sh win32/fetch_pieces.sh          # pulls musl's regex as a fallback (MIT) — harmless if libsystre present
make windows \
    WIN_CC=x86_64-w64-mingw32-gcc \
    WIN_CURL=/ucrt64 \
    WIN_LIBS="-L/ucrt64/lib -lcurl -lws2_32 -lbcrypt -lcrypt32 -lm"
./hch.exe --version
./hch.exe --selftest               # expect: 123 tests, 0 failed
```

If you installed libsystre, you may skip `fetch_pieces.sh` and add
`-DHCH_REGEX_FROM_SYSTRE` — either path satisfies `<regex.h>`; keep exactly one.

## Option B — cross-compile with zig (from Linux/macOS)

```sh
sh win32/fetch_pieces.sh
zig cc -target x86_64-windows-gnu -O2 -std=c11 -D_WIN32 \
   -Iwin32 -Iwin32/musl-regex \
   -o hch.exe hch.c win32/compat.c win32/portfs.c \
   win32/musl-regex/regcomp.c win32/musl-regex/regexec.c \
   -lcurl -lws2_32 -lbcrypt -lcrypt32 -lm            # point zig at a Windows libcurl build first
```

(libcurl is the only outside library; build it with Schannel for a no-cert-bundle
Windows experience, or MSHTTP if you prefer.)

## What the port changes (and what it doesn't)

Same on Windows as on Linux — the shared code is literally the same lines:

- 13 built-in tools, modes, swarm (agents are re-execs of `hch.exe` itself —
  `port_spawn` maps to `CreateProcess`), sessions, memory, skills, MCP client,
  hooks, vision, cost meter, trace, shimmer-free 1.4 ms-class startup.
- `calc`, `datetime`, `hash`, `json_query` are pure C — identical on every OS.
- Glob/fnmatch: hch's own engines (`hch_glob`, `h_fnmatch`), so `**`, `{a,b}`,
  `?`, `[!set]`, `~/` behave *exactly* like the POSIX build (they're unit-tested
  on every platform in `--selftest`).

Three documented v1 deltas (all intentional, all in the code next to `#ifdef _WIN32`):

1. **`--gui` prints a polite pointer to the TUI.** The web UI is glued with POSIX
   sockets+pthreads; a winsock port is queued for v2. The TUI is the full
   experience — nothing else is behind the GUI.
2. **Hook commands run via `cmd /c` without GNU `timeout`.** A misbehaving hook
   can hang for as long as it likes; keep hooks short. (POSIX builds kill them
   after 10 s.)
3. **The TUI line editor starts in cooked mode** (plain input line) — the raw-mode
   editor (arrows/ctrl-keys) is POSIX-flavored in v1; history still persists.

What still needs a human on a Windows box: a smoke pass of
`hch.exe --selftest` + `tests\matrix` equivalents, and the GUI winsock port.
The flag `#define _WIN32` keeps every delta greppable.
