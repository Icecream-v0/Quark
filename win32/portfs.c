/* hch portable wildcard engine — replaces glob(3) + fnmatch(3) with zero
 * behavior cliff: same patterns hch already accepted (POSIX segments + ** recursion
 * + one {...} alternation), same ordering (sorted), same dot-file rule
 * (a segment starting with '*' does not match dotfiles). Used on ALL platforms,
 * so the Windows build has literally nothing GNU left in the file layer. */
#ifndef _WIN32
#  include <unistd.h>
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <dirent.h>
#include <sys/stat.h>
#include "compat.h"

/* -------- h_fnmatch: *, ?, [set], [!set]; matches the WHOLE string -------- */
int h_fnmatch(const char *pat, const char *str) {
    if (!*pat) return !*str ? 0 : 1;
    switch (*pat) {
    case '*':
        /* collapse stars; try to match the rest at every position */
        while (pat[1] == '*') pat++;
        for (const char *s = str; ; s++) {
            if (h_fnmatch(pat + 1, s) == 0) return 0;
            if (!*s) return 1;
        }
    case '?':
        return (*str && *str != '/') ? h_fnmatch(pat + 1, str + 1) : 1;
    case '[': {
        if (!*str) return 1;
        const char *p = pat + 1; int neg = 0, hit = 0;
        if (*p == '!' || *p == '^') { neg = 1; p++; }
        char prev = 0;
        for (; *p && *p != ']'; p++) {
            if (*p == '-' && prev && p[1] && p[1] != ']') {
                p++;
                if ((unsigned char)*str >= (unsigned char)prev &&
                    (unsigned char)*str <= (unsigned char)*p) hit = 1;
                prev = 0;
            } else {
                if (*p == *str) hit = 1;
                prev = *p;
            }
        }
        if (*p != ']') return 1;                /* unterminated class: literal '[' */
        if (neg == hit) return 1;
        return h_fnmatch(p + 1, str + 1);
    }
    case '\\':
        if (pat[1]) { pat++; }
        return *pat == *str ? h_fnmatch(pat + 1, str + 1) : 1;
    default:
        return *pat == *str ? h_fnmatch(pat + 1, str + 1) : 1;
    }
}

/* -------- recursive glob -------- */
typedef struct { char **v; int n, cap; } strlist;
static void sl_push(strlist *l, const char *s, size_t n) {
    if (l->n >= l->cap) {
        l->cap = l->cap ? l->cap * 2 : 64;
        l->v = realloc(l->v, sizeof(char *) * l->cap);
    }
    l->v[l->n] = malloc(n + 1); memcpy(l->v[l->n], s, n); l->v[l->n][n] = 0; l->n++;
}
static int cmp_str(const void *a, const void *b) {
    return strcmp(*(char *const *)a, *(char *const *)b);
}
static int is_dir(const char *p) {
    struct stat st; return stat(p, &st) == 0 && S_ISDIR(st.st_mode);
}

/* walk: match segments[seg..] under dir; emit full paths of matches */
static void glob_walk(const char *dir, const char **segs, int seg, int nseg,
                      strlist *out, int cap) {
    if (out->n >= cap) return;
    if (seg >= nseg) {                          /* pattern consumed: dir itself matches */
        sl_push(out, dir, strlen(dir));
        return;
    }
    const char *s = segs[seg];
    int last = (seg == nseg - 1);

    if (!strcmp(s, "**")) {
        /* ** matches zero dirs… */
        glob_walk(dir, segs, seg + 1, nseg, out, cap);
        /* …or one-or-more dirs */
        DIR *d = opendir(dir);
        if (!d) return;
        struct dirent *e;
        while ((e = readdir(d)) && out->n < cap) {
            if (e->d_name[0] == '.') continue;
            char sub[4096]; snprintf(sub, sizeof sub, "%s/%s", dir, e->d_name);
            if (is_dir(sub)) glob_walk(sub, segs, seg, nseg, out, cap);
        }
        closedir(d);
        return;
    }

    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d)) && out->n < cap) {
        if (e->d_name[0] == '.' && s[0] != '.') continue;    /* glob dot rule */
        if (h_fnmatch(s, e->d_name) != 0) continue;
        char sub[4096]; snprintf(sub, sizeof sub, "%s/%s", dir, e->d_name);
        if (last) sl_push(out, sub, strlen(sub));
        else if (is_dir(sub)) glob_walk(sub, segs, seg + 1, nseg, out, cap);
    }
    closedir(d);
}

static void glob_run(const char *pattern, strlist *out, int cap) {
    char pat[4096]; snprintf(pat, sizeof pat, "%s", pattern);
    /* leading ~/ expansion */
    char expanded[4400]; const char *pp = pat;
    if (pat[0] == '~' && (pat[1] == '/' || !pat[1])) {
        const char *h = port_home();
        snprintf(expanded, sizeof expanded, "%s%s", h ? h : ".", pat + 1);
        pp = expanded;
    }
    /* split into segments; absolute patterns start at "/" */
    const char *segs[64]; char hold[4400];
    snprintf(hold, sizeof hold, "%s", pp);
    int nseg = 0;
    char *base;
    if (hold[0] == '/') { base = ""; memmove(hold, hold + 1, strlen(hold)); }
    else base = ".";
    for (char *tk = strtok(hold, "/"); tk && nseg < 64; tk = strtok(NULL, "/"))
        segs[nseg++] = tk;
    if (!nseg) { sl_push(out, base, strlen(base)); return; }

    /* one {...} alternation: expand from the ORIGINAL pattern and re-run (bounded) */
    if (strchr(pp, '{')) {
        char tmpl[4400]; snprintf(tmpl, sizeof tmpl, "%s", pp);
        char *po = strchr(tmpl, '{'), *pc = po ? strchr(po, '}') : NULL, *cm = po ? strchr(po, ',') : NULL;
        if (pc && cm && cm < pc) {
            int done = 0;
            for (char *alt = po + 1; alt < pc && out->n < cap && done < 16;) {
                char *e = alt; while (e < pc && *e != ',') e++;
                char exp2[4400];
                snprintf(exp2, sizeof exp2, "%.*s%.*s%s",
                         (int)(po - tmpl), tmpl, (int)(e - alt), alt, pc + 1);
                glob_run(exp2, out, cap);
                done++;
                alt = (e < pc) ? e + 1 : pc;
            }
            return;
        }
    }

    /* if last segment has no wildcard and pattern is a literal dir, walk it fine */
    glob_walk(base, segs, 0, nseg, out, cap);
}

/* public: fill out (one path per line, sorted, capped) like glob(3) did.
 * Returns count (may exceed cap if truncated). */
int hch_glob(const char *pattern, char *out, size_t outcap, int cap) {
    strlist l = { 0 };
    glob_run(pattern, &l, cap);
    if (l.n > 1) qsort(l.v, l.n, sizeof(char *), cmp_str);
    size_t n = 0; int shown = 0;
    if (outcap) out[0] = 0;
    for (int i = 0; i < l.n; i++) {
        size_t L = strlen(l.v[i]);
        if (n + L + 2 < outcap) {
            memcpy(out + n, l.v[i], L); n += L; out[n++] = '\n';
            shown++;
        }
        free(l.v[i]);
    }
    free(l.v);
    if (outcap) out[n] = 0;
    return l.n;
}
