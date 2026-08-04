#!/bin/sh
# fetch_pieces.sh — pull the few POSIX source pieces hch needs for a native
# Windows (mingw-w64) build. hch vendors everything it can; mingw lacks only
# <regex.h>, so we take musl libc's regex (MIT licence) verbatim.
#
#   sh win32/fetch_pieces.sh        # downloads into win32/musl-regex/
#
# Files land next to tre.h and compile with:
#   x86_64-w64-mingw32-gcc -Iwin32/musl-regex ... regcomp.c regexec.c
set -e
cd "$(dirname "$0")"
mkdir -p musl-regex

MUSL=https://git.musl-libc.org/cgit/musl/plain
for f in src/regex/regcomp.c src/regex/regexec.c src/regex/tre.h; do
  out=musl-regex/$(basename "$f")
  if [ ! -s "$out" ]; then
    echo "fetch $f"
    curl -fsSL "$MUSL/$f" -o "$out" || wget -qO "$out" "$MUSL/$f"
  fi
done

# musl's regex expects its own <regex.h> shape; provide a minimal one if the
# toolchain doesn't ship it (mingw doesn't). Only created when missing.
if [ ! -s musl-regex/regex.h ]; then
  cat > musl-regex/regex.h <<'HDR'
/* minimal POSIX <regex.h> for musl regcomp/regexec on mingw — ERE + BRE */
#ifndef _REGEX_H
#define _REGEX_H
#include <stddef.h>
typedef long regoff_t;
typedef struct { size_t re_nsub; void *__tre; } regex_t;
typedef struct { regoff_t rm_so, rm_eo; } regmatch_t;
#define REG_EXTENDED 1
#define REG_ICASE    2
#define REG_NEWLINE  4
#define REG_NOSUB    8
#define REG_NOTBOL   1
#define REG_NOTEOL   2
enum { REG_OK=0, REG_NOMATCH, REG_EBADPAT, REG_ECOLLATE, REG_ECTYPE, REG_EESCAPE,
       REG_ESUBREG, REG_EBRACK, REG_EPAREN, REG_EBRACE, REG_BADBR, REG_ERANGE,
       REG_ESPACE, REG_BADRPT, REG_ENOSYS };
int    regcomp(regex_t *, const char *, int);
int    regexec(const regex_t *, const char *, size_t, regmatch_t [], int);
size_t regerror(int, const regex_t *, char *, size_t);
void   regfree(regex_t *);
#endif
HDR
fi

echo "done: win32/musl-regex now has $(ls musl-regex | wc -l) files"
echo "next: make windows   (see docs/BUILD-WINDOWS.md)"
