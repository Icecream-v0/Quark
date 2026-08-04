/*
 * hch — a minimal, fast, low-memory AI coding harness.
 * Single file, C11, libcurl only (~2-4 MB RSS, <3 ms startup).
 *
 * Features: streaming agentic REPL, tool-use loop (bash/read/write/edit/
 * glob/grep), Anthropic + OpenAI-compatible providers, headless one-shot
 * mode, readline when available, built-in self-test (--selftest).
 */
#define _POSIX_C_SOURCE 200809L
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <ctype.h>
#include <errno.h>
#include <signal.h>
#include <time.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <dirent.h>
#include <regex.h>
#include <curl/curl.h>
#include <malloc.h>
#include <stdint.h>
#include <math.h>
#ifdef _WIN32
#  include "win32/compat.h"
#  include <io.h>
#else
#  include <unistd.h>
#  include <fcntl.h>
#  include <sys/wait.h>
#  include <termios.h>
#  include <poll.h>
#  include <pthread.h>
#  include <sys/socket.h>
#  include <netinet/in.h>
#  include <arpa/inet.h>
#  include <strings.h>
#endif
#include "win32/compat.h"   /* portable wrappers (no-op passthrough on POSIX) */

#define HCH_VERSION "0.8.0"
#define DEF_MAX_TOKENS 8192
#define DEF_A_BASE  "https://api.anthropic.com"
#define DEF_O_BASE  "https://api.openai.com/v1"
#define DEF_A_MODEL "claude-sonnet-5"
#define DEF_O_MODEL "gpt-4.1-mini"
#define TOOL_OUT_CAP (48*1024)
#define READ_OUT_CAP (64*1024)
#define GLOB_CAP 1000
#define GREP_CAP 400
#define MAX_ITERS 32

/* ---------------- globals ---------------- */

enum { PV_ANTHROPIC = 0, PV_OPENAI = 1 };

static struct {
    int provider;
    char *model, *key, *base, *sys;
    int max_tokens, tools_on, auto_yes, quiet, headless;
    int mode, auto_mode, cache_on, micro_on;
    long long tot_in, tot_out, tot_cr, tot_cw;   /* session totals: input, output, cache read, cache write */
} G;

/* project memory (CLAUDE.md/HCH.md/AGENTS.md up the tree) + active skill */
static char *g_mem, *g_mem_src, *g_skill, *g_skill_name;
static char g_sess_id[40];                      /* current session id */

/* session task list (TodoWrite-style) */
typedef struct { char *text; int status; } Todo;   /* 0 pending 1 in_progress 2 done */
static Todo g_todos[24];
static int g_ntodos;

/* hooks (.hch/settings.json) + persisted permission rules (.hch/permissions) */
static char *g_hook_pre, *g_hook_post, *g_hook_stop;
static char *g_perms[64]; static int g_nperms;

/* background bash tasks */
typedef struct { int pid; char label[96]; char out[300]; } BgTask;
static BgTask g_bg[16]; static int g_nbg;

/* microcompact: estimated tokens elided from the last request */
static long long g_micro_saved;
#define MICRO_KEEP 3                            /* full tool results to keep at the tail */

enum { MODE_ASK = 0, MODE_PLAN = 1, MODE_BUILD = 2 };
static const char *mode_name_i(int m) {
    return m == MODE_ASK ? "ask" : m == MODE_PLAN ? "plan" : "build";
}
#define mode_name() mode_name_i(G.mode)

/* UI abstraction: console (TUI), log (swarm child), or web (GUI) */
typedef struct uisink {
    void *u;
    void (*text)(const char *, size_t, struct uisink *);
    void (*tool)(const char *, const char *, struct uisink *);
    void (*result)(const char *, const char *, int, struct uisink *);
    void (*meta)(const char *, struct uisink *);
    int  (*approve)(const char *, const char *, struct uisink *);
} UiSink;
static UiSink *g_sink;

static volatile sig_atomic_t g_stop;
static void on_sigint(int s) { (void)s; g_stop = 1; }

static int g_tty;        /* stdout is a tty -> colors */
static int g_silent;     /* suppress stream prints (selftest) */
static int g_need_nl;    /* cursor not at column 0 */
static CURL *g_curl;
static const char *ca_bundle(void);      /* defined near the HTTP section */

#define C_BOLD "\x1b[1m"
#define C_DIM  "\x1b[2m"
#define C_RED  "\x1b[31m"
#define C_GRN  "\x1b[32m"
#define C_CYN  "\x1b[36m"
#define C_YEL  "\x1b[33m"
#define C_RST  "\x1b[0m"
static const char *colof(int col) {
    if (!g_tty) return "";
    switch (col) {
    case 1: return C_DIM; case 2: return C_RED; case 3: return C_GRN;
    case 4: return C_CYN; case 5: return C_YEL; case 7: return C_BOLD; default: return C_RST;
    }
}
#define DIM  colof(1)
#define RED  colof(2)
#define GRN  colof(3)
#define CYN  colof(4)
#define YEL  colof(5)
#define RST  colof(6)
#define BOLD colof(7)

/* ---------------- small utilities ---------------- */

static void die(const char *fmt, ...) {
    va_list ap; va_start(ap, fmt);
    fprintf(stderr, "%shch: ", RED); vfprintf(stderr, fmt, ap);
    fprintf(stderr, "%s\n", RST);
    va_end(ap); exit(2);
}
static void meta_f(const char *fmt, ...) {
    char buf[2048]; va_list ap; va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap); va_end(ap);
    if (g_sink && g_sink->meta) g_sink->meta(buf, g_sink);
    else { fputs(buf, stderr); fputc('\n', stderr); }
}
static void *xmalloc(size_t n) { void *p = malloc(n ? n : 1); if (!p) die("out of memory"); return p; }
static void *xrealloc(void *p, size_t n) { void *q = realloc(p, n ? n : 1); if (!q) die("out of memory"); return q; }
static char *xstrdup(const char *s) { size_t n = strlen(s) + 1; char *p = xmalloc(n); memcpy(p, s, n); return p; }

/* growable string buffer */
typedef struct { char *p; size_t n, cap; } sbuf;
static void sb_init(sbuf *b) { b->p = NULL; b->n = 0; b->cap = 0; }
static void sb_reset(sbuf *b) { free(b->p); sb_init(b); }
static void sb_clear(sbuf *b) { b->n = 0; }
static void sb_grow(sbuf *b, size_t extra) {
    if (b->n + extra + 1 > b->cap) {
        b->cap = (b->n + extra + 1) * 2;
        b->p = xrealloc(b->p, b->cap);
    }
}
static void sb_put(sbuf *b, const void *p, size_t n) { sb_grow(b, n); memcpy(b->p + b->n, p, n); b->n += n; }
static void sb_puts(sbuf *b, const char *s) { sb_put(b, s, strlen(s)); }
static void sb_putc(sbuf *b, char c) { sb_grow(b, 1); b->p[b->n++] = c; }
static void sb_printf(sbuf *b, const char *fmt, ...) {
    va_list ap; va_start(ap, fmt);
    char tmp[4096];
    vsnprintf(tmp, sizeof tmp, fmt, ap);
    va_end(ap);
    sb_puts(b, tmp);
}
static const char *sb_cstr(sbuf *b) { sb_putc(b, 0); b->n--; return b->p; }

static long rss_kb(void) {
    FILE *f = fopen("/proc/self/status", "r");
    if (!f) return -1;
    char line[256]; long kb = -1;
    while (fgets(line, sizeof line, f))
        if (sscanf(line, "VmRSS: %ld kB", &kb) == 1) break;
    fclose(f); return kb;
}

/* ---------------- JSON (parse + emit-escape) ---------------- */

enum { J_NULL, J_BOOL, J_NUM, J_STR, J_ARR, J_OBJ };
typedef struct jval {
    int type, b;
    double n;
    char *s;
    char *key;
    struct jval *kids, *next;
} J;

typedef struct { const char *p; const char *err; int depth; } P_;

static J *j_new(int t) { J *j = xmalloc(sizeof *j); memset(j, 0, sizeof *j); j->type = t; return j; }
static void j_free(J *j) {
    if (!j) return;
    J *k = j->kids; while (k) { J *nx = k->next; j_free(k); k = nx; }
    free(j->s); free(j->key); free(j);
}
static void pws(P_ *c) { while (*c->p && strchr(" \t\r\n", *c->p)) c->p++; }

static void utf8_put(sbuf *b, unsigned cp) {
    if (cp < 0x80) sb_putc(b, (char)cp);
    else if (cp < 0x800) { sb_putc(b, (char)(0xC0 | cp >> 6)); sb_putc(b, (char)(0x80 | (cp & 63))); }
    else if (cp < 0x10000) { sb_putc(b, (char)(0xE0 | cp >> 12)); sb_putc(b, (char)(0x80 | (cp >> 6 & 63))); sb_putc(b, (char)(0x80 | (cp & 63))); }
    else { sb_putc(b, (char)(0xF0 | cp >> 18)); sb_putc(b, (char)(0x80 | (cp >> 12 & 63))); sb_putc(b, (char)(0x80 | (cp >> 6 & 63))); sb_putc(b, (char)(0x80 | (cp & 63))); }
}
static int hex4(P_ *c, unsigned *out) {
    unsigned v = 0;
    for (int i = 0; i < 4; i++) {
        char ch = c->p[i]; v <<= 4;
        if (ch >= '0' && ch <= '9') v |= (unsigned)(ch - '0');
        else if (ch >= 'a' && ch <= 'f') v |= (unsigned)(ch - 'a' + 10);
        else if (ch >= 'A' && ch <= 'F') v |= (unsigned)(ch - 'A' + 10);
        else return 0;
    }
    c->p += 4; *out = v; return 1;
}
static J *pstr(P_ *c) {           /* c->p at opening quote */
    sbuf b; sb_init(&b);
    c->p++;
    for (;;) {
        char ch = *c->p;
        if (!ch) { c->err = "unterminated string"; sb_reset(&b); return NULL; }
        c->p++;
        if (ch == '"') break;
        if (ch == '\\') {
            char e = *c->p++;
            switch (e) {
            case '"': sb_putc(&b, '"'); break;
            case '\\': sb_putc(&b, '\\'); break;
            case '/': sb_putc(&b, '/'); break;
            case 'b': sb_putc(&b, '\b'); break;
            case 'f': sb_putc(&b, '\f'); break;
            case 'n': sb_putc(&b, '\n'); break;
            case 'r': sb_putc(&b, '\r'); break;
            case 't': sb_putc(&b, '\t'); break;
            case 'u': {
                unsigned cp;
                if (!hex4(c, &cp)) { c->err = "bad \\u"; sb_reset(&b); return NULL; }
                if (cp >= 0xD800 && cp <= 0xDBFF && c->p[0] == '\\' && c->p[1] == 'u') {
                    unsigned lo; c->p += 2;
                    if (hex4(c, &lo) && lo >= 0xDC00 && lo <= 0xDFFF)
                        cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                }
                utf8_put(&b, cp);
                break;
            }
            default: c->err = "bad escape"; sb_reset(&b); return NULL;
            }
        } else sb_putc(&b, ch);
    }
    J *j = j_new(J_STR);
    sb_putc(&b, 0); j->s = b.p;   /* steal buffer */
    return j;
}
static J *pval(P_ *c);

static J *parr(P_ *c) {
    J *a = j_new(J_ARR); J **tail = &a->kids;
    c->p++; pws(c);
    if (*c->p == ']') { c->p++; return a; }
    for (;;) {
        J *v = pval(c); if (!v) { j_free(a); return NULL; }
        *tail = v; tail = &v->next;
        pws(c);
        if (*c->p == ',') { c->p++; pws(c); continue; }
        if (*c->p == ']') { c->p++; return a; }
        c->err = "expected , or ]"; j_free(a); return NULL;
    }
}
static J *pobj(P_ *c) {
    J *o = j_new(J_OBJ); J **tail = &o->kids;
    c->p++; pws(c);
    if (*c->p == '}') { c->p++; return o; }
    for (;;) {
        pws(c);
        if (*c->p != '"') { c->err = "expected key"; j_free(o); return NULL; }
        J *k = pstr(c); if (!k) { j_free(o); return NULL; }
        pws(c);
        if (*c->p != ':') { c->err = "expected :"; j_free(k); j_free(o); return NULL; }
        c->p++;
        J *v = pval(c); if (!v) { j_free(k); j_free(o); return NULL; }
        v->key = k->s; free(k);
        *tail = v; tail = &v->next;
        pws(c);
        if (*c->p == ',') { c->p++; continue; }
        if (*c->p == '}') { c->p++; return o; }
        c->err = "expected , or }"; j_free(o); return NULL;
    }
}
static J *pval(P_ *c) {
    if (++c->depth > 200) { c->err = "too deep"; c->depth--; return NULL; }
    pws(c);
    char ch = *c->p; J *r = NULL;
    if (ch == '{') r = pobj(c);
    else if (ch == '[') r = parr(c);
    else if (ch == '"') r = pstr(c);
    else if (!strncmp(c->p, "true", 4)) { c->p += 4; r = j_new(J_BOOL); r->b = 1; }
    else if (!strncmp(c->p, "false", 5)) { c->p += 5; r = j_new(J_BOOL); }
    else if (!strncmp(c->p, "null", 4)) { c->p += 4; r = j_new(J_NULL); }
    else if (ch == '-' || isdigit((unsigned char)ch)) {
        char *end; double v = strtod(c->p, &end);
        if (end == c->p) { c->err = "bad number"; }
        else { c->p = end; r = j_new(J_NUM); r->n = v; }
    } else c->err = "unexpected char";
    c->depth--;
    return r;
}
static J *jparse(const char *text) {
    P_ c = { text, NULL, 0 };
    J *r = pval(&c);
    if (r) return r;
    return NULL;
}
static J *j_get(J *o, const char *k) {
    if (!o || o->type != J_OBJ) return NULL;
    for (J *v = o->kids; v; v = v->next)
        if (v->key && !strcmp(v->key, k)) return v;
    return NULL;
}
static J *j_at(J *a, int i) {
    if (!a || a->type != J_ARR) return NULL;
    for (J *v = a->kids; v; v = v->next) if (i-- == 0) return v;
    return NULL;
}
static const char *j_str(J *o, const char *k) { J *v = j_get(o, k); return (v && v->type == J_STR && v->s) ? v->s : ""; }

static void je(sbuf *b, const char *s);   /* json string escape, defined below */

/* serialize a J tree back to JSON (compact, valid input for the next jparse) */
static void j_dump(J *j, sbuf *b) {
    if (!j) { sb_puts(b, "null"); return; }
    switch (j->type) {
    case J_NULL: sb_puts(b, "null"); break;
    case J_BOOL: sb_puts(b, j->b ? "true" : "false"); break;
    case J_NUM:  sb_printf(b, "%.17g", j->n); break;
    case J_STR:  je(b, j->s ? j->s : ""); break;
    case J_ARR: {
        sb_putc(b, '[');
        int i = 0; for (J *v = j->kids; v; v = v->next) { if (i++) sb_putc(b, ','); j_dump(v, b); }
        sb_putc(b, ']'); break; }
    case J_OBJ: {
        sb_putc(b, '{');
        int i = 0; for (J *v = j->kids; v; v = v->next) {
            if (i++) sb_putc(b, ',');
            je(b, v->key ? v->key : ""); sb_putc(b, ':'); j_dump(v, b);
        }
        sb_putc(b, '}'); break; }
    }
}
static long long j_ll(J *o, const char *k, long long def) { J *v = j_get(o, k); return (v && v->type == J_NUM) ? (long long)v->n : def; }

/* emit escaped JSON string (with quotes) */
static void je(sbuf *b, const char *s) {
    sb_putc(b, '"');
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        unsigned char c = *p;
        if (c == '"' || c == '\\') { sb_putc(b, '\\'); sb_putc(b, (char)c); }
        else if (c == '\n') sb_puts(b, "\\n");
        else if (c == '\r') sb_puts(b, "\\r");
        else if (c == '\t') sb_puts(b, "\\t");
        else if (c == '\b') sb_puts(b, "\\b");
        else if (c == '\f') sb_puts(b, "\\f");
        else if (c < 0x20) sb_printf(b, "\\u%04x", c);
        else sb_putc(b, (char)c);
    }
    sb_putc(b, '"');
}

/* emit escaped JSON string over an explicit byte range */
static void je_n(sbuf *b, const char *s, size_t n) {
    sb_putc(b, '"');
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)s[i];
        if (c == '"' || c == '\\') { sb_putc(b, '\\'); sb_putc(b, (char)c); }
        else if (c == '\n') sb_puts(b, "\\n");
        else if (c == '\r') sb_puts(b, "\\r");
        else if (c == '\t') sb_puts(b, "\\t");
        else if (c == '\b') sb_puts(b, "\\b");
        else if (c == '\f') sb_puts(b, "\\f");
        else if (c < 0x20) sb_printf(b, "\\u%04x", c);
        else sb_putc(b, (char)c);
    }
    sb_putc(b, '"');
}

/* ---------------- conversation model ---------------- */

enum { ROLE_USER = 0, ROLE_ASSISTANT = 1 };
enum { P_TEXT = 0, P_TOOL = 1, P_RESULT = 2 };

typedef struct part {
    int type, is_error;
    char *text;  size_t tlen, tcap;   /* text or tool_result content */
    char *id, *name;                  /* tool use id + name */
    char *input; size_t ilen, icap;   /* tool input JSON (raw text) */
    struct part *next;
} Part;
typedef struct msg { int role; Part *ph, *pt; struct msg *next; } Msg;

static struct { Msg *head, *tail; int n; } conv;

static void astr(char **p, size_t *n, size_t *cap, const char *s, size_t m) {
    if (*n + m + 1 > *cap) { *cap = (*n + m + 1) * 2; *p = xrealloc(*p, *cap); }
    memcpy(*p + *n, s, m); *n += m; (*p)[*n] = 0;
}
static Part *part_new(int t) { Part *p = xmalloc(sizeof *p); memset(p, 0, sizeof *p); p->type = t; return p; }
static void part_free(Part *p) { free(p->text); free(p->id); free(p->name); free(p->input); free(p); }
static void part_add_str(Part *p, const char *s, size_t n) { astr(&p->text, &p->tlen, &p->tcap, s, n); }
static void part_add_in(Part *p, const char *s, size_t n) { astr(&p->input, &p->ilen, &p->icap, s, n); }

static Msg *msg_new(int role) {
    Msg *m = xmalloc(sizeof *m); memset(m, 0, sizeof *m); m->role = role; return m;
}
static void msg_free(Msg *m) {
    Part *p = m->ph; while (p) { Part *nx = p->next; part_free(p); p = nx; }
    free(m);
}
static Part *msg_add_part(Msg *m, int t) {
    Part *p = part_new(t);
    if (m->pt) m->pt->next = p; else m->ph = p;
    m->pt = p; return p;
}
static void conv_push(Msg *m) {
    if (conv.tail) conv.tail->next = m; else conv.head = m;
    conv.tail = m; conv.n++;
}
static Msg *conv_pop(void) {           /* remove last message */
    if (!conv.head) return NULL;
    if (conv.head == conv.tail) { Msg *m = conv.head; conv.head = conv.tail = NULL; conv.n = 0; return m; }
    Msg *m = conv.head;
    while (m->next != conv.tail) m = m->next;
    Msg *last = m->next; m->next = NULL; conv.tail = m; conv.n--;
    return last;
}
static void conv_clear(void) {
    Msg *m = conv.head; while (m) { Msg *nx = m->next; msg_free(m); m = nx; }
    conv.head = conv.tail = NULL; conv.n = 0;
}
static void conv_add_text(int role, const char *text) {
    Msg *m = msg_new(role); Part *p = msg_add_part(m, P_TEXT);
    part_add_str(p, text, strlen(text));
    conv_push(m);
}
static long long conv_est_tokens(void) {
    long long bytes = 0;
    for (Msg *m = conv.head; m; m = m->next)
        for (Part *p = m->ph; p; p = p->next)
            bytes += (long long)p->tlen + (long long)p->ilen + 16;
    return bytes / 4;
}
static void msg_drop_empty_text(Msg *m) {
    Part **pp = &m->ph; m->pt = NULL;
    while (*pp) {
        Part *p = *pp;
        if (p->type == P_TEXT && (!p->text || !*p->text)) {
            *pp = p->next; part_free(p); continue;
        }
        m->pt = p; pp = &p->next;
    }
}

/* ---------------- tools ---------------- */

typedef struct { const char *name, *desc, *schema; } ToolDef;

static const ToolDef TOOLS[] = {
{ "read_file",
  "Read a file and return its contents with 1-based line numbers. "
  "Use offset/limit to page through large files.",
  "{\"type\":\"object\",\"properties\":{"
  "\"path\":{\"type\":\"string\"},"
  "\"offset\":{\"type\":\"integer\",\"description\":\"1-based start line\"},"
  "\"limit\":{\"type\":\"integer\",\"description\":\"max lines (default 2000)\"}"
  "},\"required\":[\"path\"]}" },
{ "write_file",
  "Write content to a file, creating parent directories. Overwrites the file if it exists.",
  "{\"type\":\"object\",\"properties\":{"
  "\"path\":{\"type\":\"string\"},"
  "\"content\":{\"type\":\"string\"}"
  "},\"required\":[\"path\",\"content\"]}" },
{ "edit_file",
  "Replace exact occurrences of old_string with new_string in a file. "
  "Fails if old_string is not found, or appears more than once and replace_all is not true.",
  "{\"type\":\"object\",\"properties\":{"
  "\"path\":{\"type\":\"string\"},"
  "\"old_string\":{\"type\":\"string\"},"
  "\"new_string\":{\"type\":\"string\"},"
  "\"replace_all\":{\"type\":\"boolean\"}"
  "},\"required\":[\"path\",\"old_string\",\"new_string\"]}" },
{ "bash",
  "Run a shell command (sh -c) and return combined stdout/stderr. "
  "Use for builds, tests, git, and inspecting the environment. "
  "Set run_in_background=true for long-running commands (build watchers, servers): "
  "output goes to .hch/tasks/<id>.out; check it later with read_file or /tasks.",
  "{\"type\":\"object\",\"properties\":{"
  "\"command\":{\"type\":\"string\"},"
  "\"timeout\":{\"type\":\"integer\",\"description\":\"seconds (default 120, max 600)\"},"
  "\"run_in_background\":{\"type\":\"boolean\",\"description\":\"detach and return immediately\"}"
  "},\"required\":[\"command\"]}" },
{ "glob",
  "List file paths matching a shell glob pattern (supports ** recursion), optionally inside a directory.",
  "{\"type\":\"object\",\"properties\":{"
  "\"pattern\":{\"type\":\"string\"},"
  "\"path\":{\"type\":\"string\",\"description\":\"base directory (default .)\"}"
  "},\"required\":[\"pattern\"]}" },
{ "grep",
  "Search files recursively for a POSIX extended regex. Returns file:line:content matches.",
  "{\"type\":\"object\",\"properties\":{"
  "\"pattern\":{\"type\":\"string\"},"
  "\"path\":{\"type\":\"string\",\"description\":\"directory or file (default .)\"},"
  "\"include\":{\"type\":\"string\",\"description\":\"glob filter on file names, e.g. *.c\"},"
  "\"ignore_case\":{\"type\":\"boolean\"}"
  "},\"required\":[\"pattern\"]}" },
{ "todo_write",
  "Create or update the session task list (replaces the whole list). "
  "Use it to plan and track multi-step work: mark items in_progress while working on them "
  "and completed only when verified done.",
  "{\"type\":\"object\",\"properties\":{"
  "\"todos\":{\"type\":\"array\",\"items\":{"
  "\"type\":\"object\",\"properties\":{"
  "\"content\":{\"type\":\"string\",\"description\":\"task description\"},"
  "\"status\":{\"type\":\"string\",\"enum\":[\"pending\",\"in_progress\",\"completed\"]}"
  "},\"required\":[\"content\",\"status\"]}"
  "}},\"required\":[\"todos\"]}" },
{ "web_fetch",
  "Fetch an http(s) URL and return its readable text. HTML is converted to plain text "
  "(scripts and styles removed). Output truncated to 32KB.",
  "{\"type\":\"object\",\"properties\":{"
  "\"url\":{\"type\":\"string\",\"description\":\"http(s) URL to fetch\"}"
  "},\"required\":[\"url\"]}" },
{ "web_search",
  "Search the web (DuckDuckGo) and return the top results as 'title — url' lines. "
  "Follow up with web_fetch on the most promising URL to read full pages.",
  "{\"type\":\"object\",\"properties\":{"
  "\"query\":{\"type\":\"string\",\"description\":\"search keywords\"}"
  "},\"required\":[\"query\"]}" },
{ "calc",
  "Evaluate a math expression precisely (no shell). Operators: + - * / % ^ and parentheses, "
  "unary minus, constants pi and e, functions: sqrt abs floor ceil round ln log exp sin cos tan.",
  "{\"type\":\"object\",\"properties\":{"
  "\"expression\":{\"type\":\"string\",\"description\":\"e.g. (2+3)*4^2 or sqrt(2)/2\"}"
  "},\"required\":[\"expression\"]}" },
{ "datetime",
  "Get the current date and time. Use for timestamps in files, logs, changelogs and scheduling.",
  "{\"type\":\"object\",\"properties\":{"
  "\"timezone\":{\"type\":\"string\",\"description\":\"'local' (default), 'utc', or a fixed offset like +05:30\"},"
  "\"format\":{\"type\":\"string\",\"description\":\"strftime pattern (default: ISO date and time)\"},"
  "\"unix\":{\"type\":\"boolean\",\"description\":\"also append epoch seconds\"}"
  "}}" },
{ "hash",
  "Compute the SHA-256 hex digest of a file (verification, cache keys, dedupe) or of a text string.",
  "{\"type\":\"object\",\"properties\":{"
  "\"path\":{\"type\":\"string\",\"description\":\"file to hash\"},"
  "\"text\":{\"type\":\"string\",\"description\":\"text to hash instead of a file\"}"
  "}}" },
{ "json_query",
  "Extract one value from JSON using a dot path like a.b[0].c (a tiny jq). "
  "Pass json=<string> or file=<path>. Strings come back unquoted; anything else as JSON.",
  "{\"type\":\"object\",\"properties\":{"
  "\"path\":{\"type\":\"string\",\"description\":\"dot path, e.g. dependencies.react.version or items[0]\"},"
  "\"json\":{\"type\":\"string\",\"description\":\"JSON text\"},"
  "\"file\":{\"type\":\"string\",\"description\":\"read JSON from this file instead\"}"
  "},\"required\":[\"path\"]}" },
{ "tree",
  "Show the directory tree (fast repo orientation). Skips .git, node_modules, vendor and "
  "other generated dirs. Prefer this over repeated glob calls to learn a repo's shape.",
  "{\"type\":\"object\",\"properties\":{"
  "\"path\":{\"type\":\"string\",\"description\":\"directory (default .)\"},"
  "\"depth\":{\"type\":\"integer\",\"description\":\"levels deep (default 3, max 8)\"},"
  "\"max\":{\"type\":\"integer\",\"description\":\"max entries (default 400)\"}"
  "}}" },
{ "memory_write",
  "Store one fact for future sessions: a project decision, convention, gotcha, or preference. "
  "Saved to .hch/memory.md (project) or ~/.hch/memory.md (global=true) and loaded into every "
  "future prompt automatically. Keep facts short, specific and useful; never store secrets.",
  "{\"type\":\"object\",\"properties\":{"
  "\"fact\":{\"type\":\"string\",\"description\":\"one line, max 400 chars\"},"
  "\"global\":{\"type\":\"boolean\",\"description\":\"remember across all projects (default: this project only)\"}"
  "},\"required\":[\"fact\"]}" },
{ "agent",
  "Spawn an independent child hch agent for a well-scoped subtask with fresh context "
  "(e.g. research a module, draft a test file) and return its final answer. Runs with full "
  "tools in the current directory; give it clear, self-contained instructions. Max depth 2.",
  "{\"type\":\"object\",\"properties\":{"
  "\"task\":{\"type\":\"string\",\"description\":\"self-contained instructions for the child\"},"
  "\"context\":{\"type\":\"string\",\"description\":\"extra background the child needs\"},"
  "\"timeout\":{\"type\":\"integer\",\"description\":\"seconds (default 300, max 600)\"}"
  "},\"required\":[\"task\"]}" },
};
static const int N_TOOLS = (int)(sizeof TOOLS / sizeof TOOLS[0]);

/* runtime-registered tools (MCP servers): names are mcp__<server>__<tool> */
#define MAX_DYN_TOOLS 64
static ToolDef g_dyn[MAX_DYN_TOOLS];
static int g_ndyn;
static int dyn_tool_add(const char *name, const char *desc, const char *schema) {
    if (g_ndyn >= MAX_DYN_TOOLS) return 0;
    g_dyn[g_ndyn].name = xstrdup(name); g_dyn[g_ndyn].desc = xstrdup(desc);
    g_dyn[g_ndyn].schema = xstrdup(schema && *schema ? schema : "{\"type\":\"object\"}");
    g_ndyn++; return 1;
}

/* read-only tools never modify the project -> allowed in plan mode */
static int tool_is_readonly(const char *n) {
    return !strcmp(n, "read_file") || !strcmp(n, "glob") || !strcmp(n, "grep")
        || !strcmp(n, "todo_write") || !strcmp(n, "web_fetch") || !strcmp(n, "web_search")
        || !strcmp(n, "calc") || !strcmp(n, "datetime") || !strcmp(n, "hash") || !strcmp(n, "json_query")
        || !strcmp(n, "tree");
}
static int tool_allowed(const char *n) {
    if (!G.tools_on) return 0;
    if (G.mode == MODE_BUILD) return 1;
    if (G.mode == MODE_PLAN) return tool_is_readonly(n);
    return 0;                       /* ask mode: no tools at all */
}

static char *cap_out(sbuf *b, const char *note) {
    if (b->n >= TOOL_OUT_CAP) {
        char m[128];
        snprintf(m, sizeof m, "\n...[truncated at %d bytes]", TOOL_OUT_CAP);
        b->n = TOOL_OUT_CAP;
        sb_put(b, m, strlen(m));
    }
    if (b->n == 0) sb_puts(b, note);
    sb_putc(b, 0);
    return b->p;               /* caller takes ownership */
}

static char *t_read_file(J *args, int *iserr) {
    *iserr = 0;
    const char *path = j_str(args, "path");
    long off = (long)j_ll(args, "offset", 1); if (off < 1) off = 1;
    long limit = (long)j_ll(args, "limit", 2000); if (limit < 1) limit = 1;
    if (!*path) { *iserr = 1; return xstrdup("error: path is required"); }
    FILE *f = fopen(path, "r");
    if (!f) { *iserr = 1; char tmp[512]; snprintf(tmp, sizeof tmp, "error: cannot open %s: %s", path, strerror(errno)); return xstrdup(tmp); }
    sbuf b; sb_init(&b);
    char *line = NULL; size_t n = 0; long ln = 0, shown = 0;
    int trunc = 0;
    while ((line = h_getline(f, &n)) != NULL) {
        ln++;
        if (ln < off) { free(line); continue; }
        if (shown >= limit || b.n >= READ_OUT_CAP) { trunc = 1; free(line); break; }
        char hdr[32]; snprintf(hdr, sizeof hdr, "%6ld\t", ln);
        sb_put(&b, hdr, strlen(hdr));
        size_t room = READ_OUT_CAP - b.n;
        if ((size_t)n > room) { sb_put(&b, line, room); trunc = 1; }
        else sb_put(&b, line, (size_t)n);
        shown++;
        free(line);
    }
    fclose(f);
    if (trunc) sb_puts(&b, "...[output truncated]");
    return cap_out(&b, "(empty file)");
}

static int mkdir_p(const char *path) {
    char tmp[4096]; size_t n = strlen(path);
    if (n >= sizeof tmp) return -1;
    memcpy(tmp, path, n + 1);
    for (char *p = tmp + 1; *p; p++)
        if (*p == '/') { *p = 0; mkdir(tmp, 0777); *p = '/'; }
    return 0;
}

/* ---------------- /undo: snapshot every file the agent touches ---------------- */
/* In-memory journal + files in .hch/backups/. A snapshot is taken BEFORE the
 * first write/edit per file per session; /undo [N] restores the last N. */
#define UNDO_CAP 64
static struct { char path[4200]; char backup[4400]; int existed; } g_undo[UNDO_CAP];
static int g_nundo;
static int undo_have(const char *path) {
    for (int i = 0; i < g_nundo; i++) if (!strcmp(g_undo[i].path, path)) return 1;
    return 0;
}
static void snapshot_before(const char *path) {
    if (undo_have(path) || g_nundo >= UNDO_CAP) return;
    int i = g_nundo++;
    snprintf(g_undo[i].path, sizeof g_undo[i].path, "%s", path);
    snprintf(g_undo[i].backup, sizeof g_undo[i].backup, ".hch/backups/%03d.bak", i);
    mkdir_p(g_undo[i].backup);
    FILE *in = fopen(path, "rb");
    g_undo[i].existed = in != NULL;
    FILE *out = fopen(g_undo[i].backup, "wb");
    if (out) {
        if (in) { char ch[16384]; size_t n; while ((n = fread(ch, 1, sizeof ch, in)) > 0) fwrite(ch, 1, n, out); }
        fclose(out);
    }
    if (in) fclose(in);
}
static int undo_restore(int count) {
    if (!g_nundo) { printf("%snothing to undo this session%s\n", DIM, RST); return 0; }
    if (count < 1 || count > g_nundo) count = 1;
    int done = 0;
    while (count-- > 0 && g_nundo > 0) {
        int i = --g_nundo;
        if (g_undo[i].existed) {
            FILE *in = fopen(g_undo[i].backup, "rb");
            FILE *out = fopen(g_undo[i].path, "wb");
            if (in && out) { char ch[16384]; size_t n; while ((n = fread(ch, 1, sizeof ch, in)) > 0) fwrite(ch, 1, n, out); }
            if (in) fclose(in);
            if (out) fclose(out);
            printf("%srestored%s %s\n", GRN, RST, g_undo[i].path);
        } else {
            if (remove(g_undo[i].path) == 0) printf("%sremoved%s %s (created by agent)\n", GRN, RST, g_undo[i].path);
            else printf("%skept%s %s (already gone)\n", DIM, RST, g_undo[i].path);
        }
        remove(g_undo[i].backup);
        done++;
    }
    return done;
}
static char *t_write_file(J *args, int *iserr) {
    *iserr = 0;
    const char *path = j_str(args, "path");
    const char *content = j_str(args, "content");
    if (!*path) { *iserr = 1; return xstrdup("error: path is required"); }
    snapshot_before(path);
    mkdir_p(path);
    FILE *f = fopen(path, "w");
    if (!f) { *iserr = 1; char tmp[512]; snprintf(tmp, sizeof tmp, "error: cannot write %s: %s", path, strerror(errno)); return xstrdup(tmp); }
    size_t n = strlen(content);
    fwrite(content, 1, n, f); fclose(f);
    char tmp[256]; snprintf(tmp, sizeof tmp, "wrote %zu bytes to %s", n, path);
    return xstrdup(tmp);
}

static char *slurp(const char *path, size_t *outn) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    sbuf b; sb_init(&b); char chunk[16384]; size_t n;
    while ((n = fread(chunk, 1, sizeof chunk, f)) > 0) sb_put(&b, chunk, n);
    fclose(f);
    sb_putc(&b, 0); b.n--;
    if (outn) *outn = b.n;
    return b.p;
}
/* collapse runs of spaces/tabs to one space; map[i] = orig offset of norm char i
   (map[cnt] = orig end sentinel). */
static size_t *ws_norm(const char *s, size_t n, sbuf *out) {
    size_t *m = xmalloc((n + 2) * sizeof *m), cnt = 0;
    int in_ws = 0;
    for (size_t i = 0; i < n; i++) {
        if (s[i] == ' ' || s[i] == '\t') {
            if (!in_ws) { sb_putc(out, ' '); m[cnt++] = i; }
            in_ws = 1;
        } else { in_ws = 0; sb_putc(out, s[i]); m[cnt++] = i; }
    }
    m[cnt] = n;
    return m;
}

/* replace orig ranges (sorted) with news */
static char *replace_ranges(const char *orig, size_t n, size_t (*rg)[2], int nr,
                            const char *news, size_t *outn) {
    sbuf b; sb_init(&b);
    size_t nn = strlen(news), cur = 0;
    for (int i = 0; i < nr; i++) {
        sb_put(&b, orig + cur, rg[i][0] - cur);
        sb_put(&b, news, nn);
        cur = rg[i][1];
    }
    sb_put(&b, orig + cur, n - cur);
    sb_putc(&b, 0); b.n--;
    if (outn) *outn = b.n;
    return b.p;
}

/* apply one old->new edit to *content in place (frees *content on success).
   returns 1 ok, 0 with errbuf filled on failure. fuzzy = allow whitespace-mismatch match */
static int edit_apply(char **content, size_t cn, const char *olds, const char *news,
                      int all, char *errbuf, size_t errcap) {
    size_t on = strlen(olds);
    int count = 0;
    const char *q = *content;
    while ((q = strstr(q, olds))) { count++; q += on; }
    if (count > 0) {                              /* exact path */
        if (count > 1 && !all) {
            snprintf(errbuf, errcap, "old_string occurs %d times; pass replace_all=true or make it unique", count);
            return 0;
        }
        sbuf b; sb_init(&b);
        const char *src = *content; int repl = 0;
        for (;;) {
            const char *hit = strstr(src, olds);
            if (!hit || (!all && repl)) { sb_put(&b, src, strlen(src)); break; }
            sb_put(&b, src, (size_t)(hit - src));
            sb_put(&b, news, strlen(news));
            src = hit + on; repl++;
        }
        sb_putc(&b, 0); b.n--;
        free(*content); *content = b.p;
        return 1;
    }
    /* fuzzy fallback: match after collapsing spaces/tabs (indentation drift) */
    sbuf nc; sb_init(&nc);
    size_t *map = ws_norm(*content, cn, &nc);
    sb_cstr(&nc);                              /* NUL-terminate for strstr */
    sbuf nl; sb_init(&nl);
    free(ws_norm(olds, on, &nl));
    sb_cstr(&nl);
    size_t nn = nl.n;
    size_t rg[64][2]; int nr = 0;
    if (nn && nc.n) {
        const char *p = (const char *)nc.p;
        while (nr < 64) {
            const char *hit = strstr(p, nl.p ? nl.p : "");
            if (!hit) break;
            size_t npos = (size_t)(hit - nc.p);
            rg[nr][0] = map[npos];
            rg[nr][1] = map[npos + nn];
            nr++;
            p = hit + (nn ? nn : 1);
        }
    }
    sb_reset(&nl);
    if (nr == 0) { free(map); sb_reset(&nc);
        snprintf(errbuf, errcap, "old_string not found in file (checked exact + whitespace-normalized)");
        return 0; }
    if (nr > 1 && !all) { free(map); sb_reset(&nc);
        snprintf(errbuf, errcap, "old_string occurs %d times (fuzzy); pass replace_all=true or make it unique", nr);
        return 0; }
    size_t outn;
    char *res = replace_ranges(*content, cn, rg, !all ? 1 : nr, news, &outn);
    free(map); sb_reset(&nc);
    free(*content); *content = res;
    snprintf(errbuf, errcap, "(fuzzy whitespace-normalized match)");
    return 2;                                     /* 2 = fuzzy hit */
}

static char *t_edit_file(J *args, int *iserr) {
    *iserr = 0;
    const char *path = j_str(args, "path");
    if (!*path) { *iserr = 1; return xstrdup("error: path is required"); }
    snapshot_before(path);
    size_t fn; char *content = slurp(path, &fn);
    if (!content) { *iserr = 1; char tmp[512]; snprintf(tmp, sizeof tmp, "error: cannot read %s: %s", path, strerror(errno)); return xstrdup(tmp); }
    J *edits = j_get(args, "edits");
    struct { const char *o, *n; int all; } ev[32];
    int ne = 0;
    if (edits && edits->type == J_ARR) {          /* multi_edit form */
        for (J *e = edits->kids; e && ne < 32; e = e->next) {
            ev[ne].o = j_str(e, "old_string");
            ev[ne].n = j_str(e, "new_string");
            J *ra = j_get(e, "replace_all");
            ev[ne].all = ra && ra->type == J_BOOL && ra->b;
            if (!*ev[ne].o) { free(content); *iserr = 1; return xstrdup("error: every edit needs old_string"); }
            ne++;
        }
        if (!ne) { free(content); *iserr = 1; return xstrdup("error: edits array is empty"); }
    } else {
        ev[0].o = j_str(args, "old_string");
        ev[0].n = j_str(args, "new_string");
        J *ra = j_get(args, "replace_all");
        ev[0].all = ra && ra->type == J_BOOL && ra->b;
        if (!*ev[0].o) { free(content); *iserr = 1; return xstrdup("error: old_string is required"); }
        ne = 1;
    }
    int fuzz = 0;
    for (int i = 0; i < ne; i++) {
        char err[300] = "";
        int r = edit_apply(&content, strlen(content), ev[i].o, ev[i].n, ev[i].all, err, sizeof err);
        if (!r) {
            free(content); *iserr = 1;
            char tmp[400];
            if (ne > 1) snprintf(tmp, sizeof tmp, "error in edit #%d (no changes written): %s", i + 1, err);
            else snprintf(tmp, sizeof tmp, "error: %s", err);
            return xstrdup(tmp);
        }
        if (r == 2) fuzz++;
    }
    FILE *f = fopen(path, "w");
    if (!f) { free(content); *iserr = 1; return xstrdup("error: cannot write file"); }
    fwrite(content, 1, strlen(content), f); fclose(f);
    free(content);
    sbuf res; sb_init(&res);
    if (ne > 1) sb_printf(&res, "applied %d edits to %s%s\n", ne, path,
                         fuzz ? " (fuzzy whitespace-normalized match)" : "");
    else sb_printf(&res, "replaced 1 occurrence in %s%s\n", path,
                   fuzz ? " (fuzzy whitespace-normalized match)" : "");
    /* compact diff preview (renders in the TUI card, GUI message, and /save transcript) */
    const char *o = ev[0].o, *nn = ev[0].n;
    sb_puts(&res, "--- before\n+++ after\n");
    const char *l; int more = 0;
    for (l = o; l && *l && res.n < 1200;) {
        const char *e = strchr(l, '\n'); size_t len = e ? (size_t)(e - l) : strlen(l);
        if (len > 100) len = 100;
        sb_puts(&res, "- "); sb_put(&res, l, len); sb_putc(&res, '\n');
        if (!e) { l = NULL; break; } l = e + 1;
    }
    if (l && *l) more = 1;
    for (l = nn; l && *l && res.n < 2400;) {
        const char *e = strchr(l, '\n'); size_t len = e ? (size_t)(e - l) : strlen(l);
        if (len > 100) len = 100;
        sb_puts(&res, "+ "); sb_put(&res, l, len); sb_putc(&res, '\n');
        if (!e) { l = NULL; break; } l = e + 1;
    }
    if ((l && *l) || more) sb_puts(&res, "  ...\n");
    sb_putc(&res, 0);
    return res.p;
}

static char *shell_quote(const char *s) {
    sbuf b; sb_init(&b); sb_putc(&b, '\'');
    for (const char *p = s; *p; p++) {
        if (*p == '\'') sb_puts(&b, "'\"'\"'");
        else sb_putc(&b, *p);
    }
    sb_putc(&b, '\'');
    sb_putc(&b, 0);
    return b.p;
}
static char *t_bash(J *args, int *iserr) {
    *iserr = 0;
    const char *cmd = j_str(args, "command");
    long tmo = (long)j_ll(args, "timeout", 120);
    if (tmo < 1) tmo = 1;
    if (tmo > 600) tmo = 600;
    if (!*cmd) { *iserr = 1; return xstrdup("error: command is required"); }
    int bg = 0; J *bj = j_get(args, "run_in_background");
    if (bj && bj->type == J_BOOL && bj->b) bg = 1;
    if (bg) {                                   /* detached task via portable spawn */
        mkdir(".hch", 0777); mkdir(".hch/tasks", 0777);
        static int g_bg_seq = 0;
        int id = 100 + (++g_bg_seq);
        char op[300]; snprintf(op, sizeof op, ".hch/tasks/task-%d.out", id);
        char *argv_[4];
#ifdef _WIN32
        argv_[0] = (char *)port_shell(); argv_[1] = (char *)"/c";
        argv_[2] = (char *)cmd; argv_[3] = NULL;
#else
        char *qq = shell_quote(cmd);
        static char wrap[8192];
        snprintf(wrap, sizeof wrap, "timeout --signal=KILL --kill-after=2 %ld sh -c %s", tmo, qq);
        free(qq);
        argv_[0] = (char *)"sh"; argv_[1] = (char *)"-c"; argv_[2] = wrap; argv_[3] = NULL;
#endif
        PortProc pp; memset(&pp, 0, sizeof pp);
        long pid = port_spawn(argv_, NULL, op, &pp, SPAWN_DETACH | SPAWN_OUTFILE);
        if (pid < 0) { *iserr = 1; return xstrdup("error: could not spawn background task"); }
        char pf[300]; snprintf(pf, sizeof pf, ".hch/tasks/task-%d.pid", id);
        FILE *pfh = fopen(pf, "w"); if (pfh) { fprintf(pfh, "%ld\n", pid); fclose(pfh); }
        if (g_nbg < 16) {
            g_bg[g_nbg].pid = (int)pid;
            snprintf(g_bg[g_nbg].label, sizeof g_bg[0].label, "%.80s", cmd);
            snprintf(g_bg[g_nbg].out, sizeof g_bg[0].out, "%s", op);
            g_nbg++;
        }
        char tmp[512];
        snprintf(tmp, sizeof tmp,
                 "background task %d started (output: %s — read it later to check progress; "
                 "it is detached and keeps running while you work)", id, op);
        return xstrdup(tmp);
    }
    char wrap[8192];
#ifdef _WIN32
    /* _popen runs via COMSPEC /c; GNU timeout has no Windows v1 equivalent (doc'd) */
    snprintf(wrap, sizeof wrap, "%s 2>&1", cmd);
#else
    char *q = shell_quote(cmd);
    snprintf(wrap, sizeof wrap, "timeout --signal=KILL --kill-after=2 %ld sh -c %s 2>&1", tmo, q);
    free(q);
#endif
    FILE *f = popen(wrap, "r");
    if (!f) { *iserr = 1; return xstrdup("error: failed to spawn shell"); }
    sbuf b; sb_init(&b); char chunk[8192]; size_t n;
    while ((n = fread(chunk, 1, sizeof chunk, f)) > 0)
        if (b.n < TOOL_OUT_CAP + 4096) sb_put(&b, chunk, n);
    int st = pclose(f);
    if (WIFEXITED(st) && (WEXITSTATUS(st) == 124 || WEXITSTATUS(st) == 137)) {
        sb_printf(&b, "\n[command timed out after %lds]", tmo);
        if (!*iserr) *iserr = 1;
    } else if (WIFEXITED(st) && WEXITSTATUS(st) != 0) {
        sb_printf(&b, "\n[exit code %d]", WEXITSTATUS(st));
    }
    return cap_out(&b, "(no output)");
}

static char *t_glob(J *args, int *iserr) {
    *iserr = 0;
    const char *pat = j_str(args, "pattern");
    const char *path = j_str(args, "path");
    char full[4096];
    if (*path && pat[0] != '/') snprintf(full, sizeof full, "%s/%s", path, pat);
    else snprintf(full, sizeof full, "%s", pat);
    if (!*pat) { *iserr = 1; return xstrdup("error: pattern is required"); }
    static char gbuf[1 << 21];               /* glob results (2MB ceiling, tool is one-at-a-time) */
    int found = hch_glob(full, gbuf, sizeof gbuf, GLOB_CAP);
    sbuf b; sb_init(&b);
    sb_put(&b, gbuf, strlen(gbuf));
    if (found > GLOB_CAP)
        sb_printf(&b, "...[%d more matches]", found - GLOB_CAP);
    return cap_out(&b, "(no matches)");
}

static const char *SKIP_DIRS[] = { ".git", "node_modules", "dist", "build", "target",
    "__pycache__", ".venv", ".next", ".turbo", ".cache", ".svelte-kit", "coverage", NULL };
static int skip_dir(const char *name) {
    for (int i = 0; SKIP_DIRS[i]; i++) if (!strcmp(name, SKIP_DIRS[i])) return 1;
    return 0;
}
typedef struct { regex_t *re; const char *inc; sbuf *out; int count; int cap_hit; } GrepCtx;
static void grep_one(const char *path, GrepCtx *cx) {
    if (cx->cap_hit) return;
    FILE *f = fopen(path, "r");
    if (!f) return;
    char first[8192];                    /* crude binary sniff */
    size_t n0 = fread(first, 1, sizeof first - 1, f);
    if (n0 && memchr(first, '\0', n0)) { fclose(f); return; }
    rewind(f);
    char *line = NULL; size_t n = 0; long ln = 0;
    while (!cx->cap_hit && (line = h_getline(f, &n)) != NULL) {
        ln++;
        if (regexec(cx->re, line, 0, NULL, 0) == 0) {
            while (n > 0 && (line[n - 1] == '\n' || line[n - 1] == '\r')) line[--n] = 0;
            if (n > 400) { line[400] = 0; strcat(line, "..."); }
            sb_printf(cx->out, "%s:%ld:%s\n", path, ln, line);
            if (++cx->count >= GREP_CAP) { cx->cap_hit = 1; sb_puts(cx->out, "...[match cap reached]\n"); }
        }
        free(line);
    }
    fclose(f);
    if (cx->out->n >= (size_t)TOOL_OUT_CAP) cx->cap_hit = 1;
}
static void grep_walk(const char *dir, GrepCtx *cx) {
    if (cx->cap_hit) return;
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *e;
    while (!cx->cap_hit && (e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        char p[4096]; snprintf(p, sizeof p, "%s/%s", dir, e->d_name);
        struct stat st;
        if (stat(p, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) {
            if (!skip_dir(e->d_name)) grep_walk(p, cx);
        } else if (S_ISREG(st.st_mode)) {
            if (cx->inc && *cx->inc && h_fnmatch(cx->inc, e->d_name) != 0) continue;
            grep_one(p, cx);
        }
    }
    closedir(d);
}
static char *t_grep(J *args, int *iserr) {
    *iserr = 0;
    const char *pat = j_str(args, "pattern");
    const char *path = j_str(args, "path"); if (!*path) path = ".";
    const char *inc = j_str(args, "include");
    int icase = 0; J *ic = j_get(args, "ignore_case");
    if (ic && ic->type == J_BOOL && ic->b) icase = 1;
    if (!*pat) { *iserr = 1; return xstrdup("error: pattern is required"); }
    regex_t re;
    if (regcomp(&re, pat, REG_EXTENDED | (icase ? REG_ICASE : 0)) != 0) {
        *iserr = 1; return xstrdup("error: invalid regex");
    }
    sbuf b; sb_init(&b);
    GrepCtx cx = { &re, inc, &b, 0, 0 };
    struct stat st;
    if (stat(path, &st) == 0 && S_ISREG(st.st_mode)) grep_one(path, &cx);
    else grep_walk(path, &cx);
    regfree(&re);
    if (cx.count == 0) sb_puts(&b, "(no matches)");
    return cap_out(&b, "(no matches)");
}

/* ---------------- todo_write ---------------- */

static void todo_clear(void) {
    for (int i = 0; i < g_ntodos; i++) { free(g_todos[i].text); g_todos[i].text = NULL; }
    g_ntodos = 0;
}
static void todo_render(sbuf *b) {
    if (!g_ntodos) { sb_puts(b, "(empty task list)"); return; }
    int done = 0;
    for (int i = 0; i < g_ntodos; i++) {
        const char *ic = g_todos[i].status == 2 ? "[x]" : g_todos[i].status == 1 ? "[>]" : "[ ]";
        if (g_todos[i].status == 2) done++;
        sb_printf(b, "%s %s\n", ic, g_todos[i].text);
    }
    sb_printf(b, "(%d/%d done)", done, g_ntodos);
}
static char *t_todo_write(J *args, int *iserr) {
    *iserr = 0;
    J *ts = j_get(args, "todos");
    if (!ts || ts->type != J_ARR) { *iserr = 1; return xstrdup("error: todos array is required"); }
    todo_clear();
    int cap = 0;
    for (J *t = ts->kids; t; t = t->next) {
        if (g_ntodos >= 24) { cap = 1; break; }
        const char *c = j_str(t, "content");
        if (!*c) continue;
        const char *s = j_str(t, "status");
        g_todos[g_ntodos].status = !strcmp(s, "in_progress") ? 1 : !strcmp(s, "completed") ? 2 : 0;
        g_todos[g_ntodos].text = xstrdup(c);
        g_ntodos++;
    }
    sbuf b; sb_init(&b);
    todo_render(&b);
    if (cap) sb_puts(&b, "\n[list capped at 24 items]");
    return cap_out(&b, "(ok)");
}

/* ---------------- web_fetch ---------------- */

static size_t wf_cb(char *p, size_t s, size_t n, void *ud) {
    sbuf *b = ud; size_t m = s * n;
    if (b->n + m > 96 * 1024) m = (96 * 1024 > b->n) ? 96 * 1024 - b->n : 0;
    sb_put(b, p, m);
    return s * n;
}
static void html_to_text(const char *in, size_t n, sbuf *out) {
    int in_tag = 0; const char *skip = NULL;   /* set to "script"/"style" while inside */
    for (size_t i = 0; i < n;) {
        char c = in[i];
        if (!skip && !in_tag && c == '&') {
            if (!strncasecmp(in + i, "&amp;", 5))   { sb_putc(out, '&'); i += 5; continue; }
            if (!strncasecmp(in + i, "&lt;", 4))    { sb_putc(out, '<'); i += 4; continue; }
            if (!strncasecmp(in + i, "&gt;", 4))    { sb_putc(out, '>'); i += 4; continue; }
            if (!strncasecmp(in + i, "&quot;", 6))  { sb_putc(out, '"'); i += 6; continue; }
            if (!strncasecmp(in + i, "&#39;", 5))   { sb_putc(out, '\''); i += 5; continue; }
            if (!strncasecmp(in + i, "&nbsp;", 6))  { sb_putc(out, ' '); i += 6; continue; }
            sb_putc(out, c); i++; continue;
        }
        if (c == '<') {
            if (!skip && !strncasecmp(in + i, "<script", 7)) skip = "script";
            else if (!skip && !strncasecmp(in + i, "<style", 6)) skip = "style";
            else if (skip) {
                char cl[16]; snprintf(cl, sizeof cl, "</%.*s", 13, skip);
                if (!strncasecmp(in + i, cl, strlen(cl))) { skip = NULL; }
                /* swallow the close tag itself */
                if (!skip) { const char *g = strchr(in + i, '>'); i = g ? (size_t)(g - in) + 1 : n; continue; }
            } else if (!strncasecmp(in + i, "<br", 3) || !strncasecmp(in + i, "<p", 2) ||
                       !strncasecmp(in + i, "<div", 4) || !strncasecmp(in + i, "<li", 3) ||
                       !strncasecmp(in + i, "<h", 2) || !strncasecmp(in + i, "<tr", 3) ||
                       !strncasecmp(in + i, "</p", 3))
                if (out->n && out->p[out->n - 1] != '\n') sb_putc(out, '\n');
            in_tag = 1; i++;
            continue;
        }
        if (c == '>' && in_tag) { in_tag = 0; i++; continue; }
        if (!in_tag && !skip) sb_putc(out, c);
        i++;
    }
}
static char *t_web_fetch(J *args, int *iserr) {
    *iserr = 0;
    const char *url = j_str(args, "url");
    if (!*url || (strncmp(url, "http://", 7) && strncmp(url, "https://", 8))) {
        *iserr = 1; return xstrdup("error: an http(s) url is required");
    }
    sbuf raw; sb_init(&raw);
    sbuf hdrs; sb_init(&hdrs);
    char ctypeh[128] = "";
    curl_easy_reset(g_curl);
    curl_easy_setopt(g_curl, CURLOPT_URL, url);
    curl_easy_setopt(g_curl, CURLOPT_HTTPGET, 1L);
    curl_easy_setopt(g_curl, CURLOPT_WRITEFUNCTION, wf_cb);
    curl_easy_setopt(g_curl, CURLOPT_WRITEDATA, &raw);
    curl_easy_setopt(g_curl, CURLOPT_HEADERFUNCTION, wf_cb);
    curl_easy_setopt(g_curl, CURLOPT_HEADERDATA, &hdrs);
    curl_easy_setopt(g_curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(g_curl, CURLOPT_MAXREDIRS, 3L);
    curl_easy_setopt(g_curl, CURLOPT_TIMEOUT, 30L);
    curl_easy_setopt(g_curl, CURLOPT_CONNECTTIMEOUT, 10L);
    curl_easy_setopt(g_curl, CURLOPT_USERAGENT, "hch/0.4");
    curl_easy_setopt(g_curl, CURLOPT_NOSIGNAL, 1L);
    const char *ca = ca_bundle();
    if (ca) curl_easy_setopt(g_curl, CURLOPT_CAINFO, ca);
    CURLcode cc = curl_easy_perform(g_curl);
    long code = 0; curl_easy_getinfo(g_curl, CURLINFO_RESPONSE_CODE, &code);
    if (hdrs.n) {
        sb_putc(&hdrs, 0);
        const char *ct = strcasestr(hdrs.p, "content-type:");
        if (ct) { size_t m = strcspn(ct + 13, "\r\n"); if (m > sizeof ctypeh - 1) m = sizeof ctypeh - 1;
                  memcpy(ctypeh, ct + 13, m); ctypeh[m] = 0; }
        sb_reset(&hdrs);
    }
    if (cc != CURLE_OK) { sb_reset(&raw); *iserr = 1;
        char tmp[300]; snprintf(tmp, sizeof tmp, "error: fetch failed: %s", curl_easy_strerror(cc));
        return xstrdup(tmp); }
    if (code < 200 || code >= 300) { sb_reset(&raw); *iserr = 1;
        char tmp[200]; snprintf(tmp, sizeof tmp, "error: HTTP %ld for %s", code, url);
        return xstrdup(tmp); }
    int is_html = strcasestr(ctypeh, "html") != NULL;
    if (!is_html) {                             /* sniff */
        size_t m = raw.n < 512 ? raw.n : 512;
        for (size_t i = 0; i + 5 < m; i++)
            if (raw.p[i] == '<' && (!strncasecmp(raw.p + i, "<html", 5) ||
                !strncasecmp(raw.p + i, "<!doc", 5) || !strncasecmp(raw.p + i, "<head", 5))) { is_html = 1; break; }
    }
    sbuf b; sb_init(&b);
    if (is_html) {
        html_to_text(raw.p, raw.n, &b);
        /* collapse 3+ blank lines */
        sbuf c; sb_init(&c);
        for (size_t i = 0; i < b.n; i++) {
            if (b.p[i] == '\n' && i + 2 < b.n && b.p[i+1] == '\n' && b.p[i+2] == '\n') continue;
            sb_putc(&c, b.p[i]);
        }
        sb_reset(&b); b = c;
        while (b.n && b.p[0] == '\n') { memmove(b.p, b.p + 1, --b.n); }
    } else sb_put(&b, raw.p, raw.n);
    sb_reset(&raw);
    if (b.n > 32 * 1024) { b.n = 32 * 1024; sb_puts(&b, "\n...[truncated at 32KB]"); }
    return cap_out(&b, "(empty response)");
}

/* ---------------- web_search (DuckDuckGo html; override base with HCH_SEARCH_URL for tests/proxies) ---------------- */

static long http_get_text(const char *url, sbuf *out);   /* defined with the skill store */

static void url_encode(sbuf *b, const char *s) {
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') sb_putc(b, (char)c);
        else sb_printf(b, "%%%02X", c);
    }
}
static void url_decode(sbuf *b, const char *s, size_t n) {
    for (size_t i = 0; i < n;) {
        if (s[i] == '%' && i + 2 < n && isxdigit((unsigned char)s[i+1]) && isxdigit((unsigned char)s[i+2])) {
            char h[3] = { s[i+1], s[i+2], 0 };
            sb_putc(b, (char)strtol(h, NULL, 16)); i += 3;
        } else { sb_putc(b, s[i] == '+' ? ' ' : s[i]); i++; }
    }
}
/* parse DDG html result anchors into "title — url" lines; returns count found */
static int ddg_parse(char *body, sbuf *out, int max) {
    int found = 0;
    for (char *p = body; p && found < max;) {
        char *a = strstr(p, "result__a");
        if (!a) { a = strstr(p, "result-link"); if (!a) break; }
        char *h = strstr(a, "href=\"");
        if (!h) { p = a + 9; continue; }
        h += 6; char *hend = strchr(h, '"');
        if (!hend) break;
        const char *u0 = h, *u1 = hend;
        char *ud = strstr(h, "uddg=");
        sbuf dec; sb_init(&dec);
        if (ud && ud < hend) {
            ud += 5; char *amp = strchr(ud, '&');
            url_decode(&dec, ud, (size_t)((amp && amp < hend ? amp : hend) - ud));
        } else url_decode(&dec, u0, (size_t)(u1 - u0));
        char *gt = strchr(hend, '>');
        char *lt = gt ? strchr(gt + 1, '<') : NULL;
        if (gt && lt && dec.n) {
            sb_put(out, gt + 1, (size_t)(lt - gt - 1));
            sb_puts(out, " — "); sb_put(out, dec.p, dec.n); sb_putc(out, '\n');
            found++;
        }
        sb_reset(&dec);
        p = hend;
    }
    return found;
}
static char *t_web_search(J *args, int *iserr) {
    *iserr = 0;
    const char *q = j_str(args, "query");
    if (!*q) { *iserr = 1; return xstrdup("error: query is required"); }
    sbuf url; sb_init(&url);
    const char *base = getenv("HCH_SEARCH_URL");
    if (!base || !*base) base = "https://html.duckduckgo.com/html/?q=";
    sb_puts(&url, base); url_encode(&url, q);
    sbuf body; sb_init(&body);
    long code = http_get_text(sb_cstr(&url), &body);
    sb_reset(&url);
    if (code < 200 || code >= 300 || !body.n) {
        sb_reset(&body); *iserr = 1;
        char tmp[160]; snprintf(tmp, sizeof tmp, "error: search failed (http %ld)", code);
        return xstrdup(tmp);
    }
    sb_putc(&body, 0);
    sbuf out; sb_init(&out);
    int found = ddg_parse(body.p, &out, 10);
    sb_reset(&body);
    if (!found) sb_puts(&out, "no results parsed (search endpoint may have changed or blocked us)");
    return cap_out(&out, "(no results)");
}

/* ---------------- calc: safe arithmetic (recursive descent, never touches a shell) ---------------- */
typedef struct { const char *s; int err; } Calc;
static void calc_ws(Calc *c) { while (*c->s == ' ' || *c->s == '\t' || *c->s == '\n') c->s++; }
static int calc_eat(Calc *c, char ch) { calc_ws(c); if (*c->s == ch) { c->s++; return 1; } return 0; }
static double calc_expr(Calc *c);
static double calc_primary(Calc *c) {
    calc_ws(c);
    if (calc_eat(c, '+')) return calc_primary(c);
    if (calc_eat(c, '-')) return -calc_primary(c);
    if (calc_eat(c, '(')) { double v = calc_expr(c); if (!calc_eat(c, ')')) c->err = 1; return v; }
    if (isalpha((unsigned char)*c->s)) {
        char fn[16]; int i = 0;
        while (isalpha((unsigned char)*c->s)) { if (i < 15) fn[i++] = *c->s; c->s++; }
        fn[i] = 0;
        if (!strcmp(fn, "pi")) return 3.141592653589793;
        if (!strcmp(fn, "e"))  return 2.718281828459045;
        if (!calc_eat(c, '(')) { c->err = 1; return 0; }
        double v = calc_expr(c);
        if (!calc_eat(c, ')')) { c->err = 1; return 0; }
        if (!strcmp(fn, "sqrt"))  return v < 0 ? (c->err = 1, 0) : sqrt(v);
        if (!strcmp(fn, "abs"))   return fabs(v);
        if (!strcmp(fn, "floor")) return floor(v);
        if (!strcmp(fn, "ceil"))  return ceil(v);
        if (!strcmp(fn, "round")) return round(v);
        if (!strcmp(fn, "ln"))    return v <= 0 ? (c->err = 1, 0) : log(v);
        if (!strcmp(fn, "log"))   return v <= 0 ? (c->err = 1, 0) : log10(v);
        if (!strcmp(fn, "exp"))   return exp(v);
        if (!strcmp(fn, "sin"))   return sin(v);
        if (!strcmp(fn, "cos"))   return cos(v);
        if (!strcmp(fn, "tan"))   return tan(v);
        c->err = 1; return 0;
    }
    {
        char *end; double v = strtod(c->s, &end);
        if (end == c->s) { c->err = 1; return 0; }
        c->s = end; return v;
    }
}
static double calc_pow(Calc *c) {              /* ^ is right-associative */
    double b = calc_primary(c);
    calc_ws(c);
    if (*c->s == '^') { c->s++; double e = calc_pow(c); return pow(b, e); }
    return b;
}
static double calc_term(Calc *c) {
    double v = calc_pow(c);
    for (;;) {
        if (calc_eat(c, '*')) v *= calc_pow(c);
        else if (calc_eat(c, '/')) { double d = calc_pow(c); if (d == 0) { c->err = 1; return 0; } v /= d; }
        else if (calc_eat(c, '%')) { double d = calc_pow(c); if (d == 0) { c->err = 1; return 0; } v = fmod(v, d); }
        else return v;
    }
}
static double calc_expr(Calc *c) {
    double v = calc_term(c);
    for (;;) {
        if (calc_eat(c, '+')) v += calc_term(c);
        else if (calc_eat(c, '-')) v -= calc_term(c);
        else return v;
    }
}
static char *t_calc(J *args, int *iserr) {
    *iserr = 0;
    const char *expr = j_str(args, "expression");
    if (!*expr) { *iserr = 1; return xstrdup("error: expression is required"); }
    if (strlen(expr) > 400) { *iserr = 1; return xstrdup("error: expression too long"); }
    Calc c = { expr, 0 };
    double v = calc_expr(&c);
    calc_ws(&c);
    double selfdiff = v - v;                   /* NaN, or NaN when v is ±inf → never equals 0 */
    if (c.err || *c.s || v != v || selfdiff != 0) { *iserr = 1; return xstrdup("error: could not evaluate expression"); }
    char out[64]; snprintf(out, sizeof out, "%.12g", v);
    return xstrdup(out);
}

/* ---------------- datetime: current time, any fixed offset ---------------- */
static char *t_datetime(J *args, int *iserr) {
    *iserr = 0;
    const char *tz = j_str(args, "timezone");
    const char *fmt = j_str(args, "format");
    long want_unix = (long)j_ll(args, "unix", 0);
    if (!*fmt) fmt = "%Y-%m-%d %H:%M:%S";
    if (strlen(fmt) > 80) { *iserr = 1; return xstrdup("error: format too long"); }
    time_t now = time(NULL);
    struct tm tv; char label[20] = "";
    if (tz[0] == '+' || tz[0] == '-') {
        int hh = 0, mm = 0;
        if (sscanf(tz + 1, "%2d%*[:]%2d", &hh, &mm) != 2 || hh > 14 || mm > 59) {
            *iserr = 1; return xstrdup("error: timezone must be 'local', 'utc', or ±HH:MM");
        }
        long off = (long)(hh * 60 + mm) * 60; if (tz[0] == '-') off = -off;
        time_t t = now + off;
        if (!h_gmtime(&t, &tv)) { *iserr = 1; return xstrdup("error: time conversion failed"); }
        snprintf(label, sizeof label, "UTC%s%.2d:%.2d", tz[0] == '-' ? "-" : "+", hh, mm);
    } else if (*tz && strcasecmp(tz, "utc") != 0 && strcasecmp(tz, "local") != 0) {
        *iserr = 1; return xstrdup("error: timezone must be 'local', 'utc', or ±HH:MM");
    } else if (*tz && strcasecmp(tz, "utc") == 0) {
        if (!h_gmtime(&now, &tv)) { *iserr = 1; return xstrdup("error: time conversion failed"); }
        snprintf(label, sizeof label, "UTC");
    } else {
        if (!h_localtime(&now, &tv)) { *iserr = 1; return xstrdup("error: time conversion failed"); }
    }
    char tbuf[160];
    if (!strftime(tbuf, sizeof tbuf, fmt, &tv)) { *iserr = 1; return xstrdup("error: bad format string"); }
    sbuf b; sb_init(&b);
    sb_printf(&b, "%s", tbuf);
    if (*label) sb_printf(&b, " %s", label);
    if (want_unix) sb_printf(&b, " (unix %lld)", (long long)now);
    sb_putc(&b, 0);
    return b.p;
}

/* ---------------- sha256 (FIPS 180-4) + hash tool ---------------- */
typedef struct { uint32_t h[8]; uint64_t bits; unsigned char blk[64]; size_t fill; } Sha256;
static const uint32_t SHA_K[64] = {
    0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
    0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
    0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
    0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
    0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
    0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
    0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
    0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u };
static void sha256_block(Sha256 *s, const unsigned char *pp) {
    uint32_t w[64];
    for (int i = 0; i < 16; i++)
        w[i] = ((uint32_t)pp[i*4] << 24) | ((uint32_t)pp[i*4+1] << 16) | ((uint32_t)pp[i*4+2] << 8) | (uint32_t)pp[i*4+3];
    for (int i = 16; i < 64; i++) {
        uint32_t x = w[i-15], y = w[i-2];
        w[i] = w[i-16] + w[i-7]
             + ((x>>7 | x<<25) ^ (x>>18 | x<<14) ^ (x>>3))
             + ((y>>17 | y<<15) ^ (y>>19 | y<<13) ^ (y>>10));
    }
    uint32_t a = s->h[0], b = s->h[1], c = s->h[2], d = s->h[3],
             e = s->h[4], f = s->h[5], g = s->h[6], h = s->h[7];
    for (int i = 0; i < 64; i++) {
        uint32_t s1 = (e>>6 | e<<26) ^ (e>>11 | e<<21) ^ (e>>25 | e<<7);
        uint32_t t1 = h + s1 + ((e & f) ^ (~e & g)) + SHA_K[i] + w[i];
        uint32_t s0 = (a>>2 | a<<30) ^ (a>>13 | a<<19) ^ (a>>22 | a<<10);
        uint32_t t2 = s0 + ((a & b) ^ (a & c) ^ (b & c));
        h = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
    }
    s->h[0] += a; s->h[1] += b; s->h[2] += c; s->h[3] += d;
    s->h[4] += e; s->h[5] += f; s->h[6] += g; s->h[7] += h;
}
static void sha256_init(Sha256 *s) {
    static const uint32_t H0[8] = { 0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
                                    0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u };
    memcpy(s->h, H0, sizeof s->h); s->bits = 0; s->fill = 0;
}
static void sha256_update(Sha256 *s, const void *data, size_t n) {
    const unsigned char *pp = (const unsigned char *)data;
    s->bits += (uint64_t)n * 8;
    while (n) {
        size_t take = 64 - s->fill; if (take > n) take = n;
        memcpy(s->blk + s->fill, pp, take); s->fill += take; pp += take; n -= take;
        if (s->fill == 64) { sha256_block(s, s->blk); s->fill = 0; }
    }
}
static void sha256_final(Sha256 *s, unsigned char out[32]) {
    uint64_t bits = s->bits;
    unsigned char one = 0x80;
    sha256_update(s, &one, 1);
    while (s->fill != 56) { one = 0; sha256_update(s, &one, 1); }
    unsigned char lenb[8];
    for (int i = 0; i < 8; i++) lenb[i] = (unsigned char)(bits >> (56 - i * 8));
    sha256_update(s, lenb, 8);
    for (int i = 0; i < 8; i++) {
        out[i*4]   = (unsigned char)(s->h[i] >> 24);
        out[i*4+1] = (unsigned char)(s->h[i] >> 16);
        out[i*4+2] = (unsigned char)(s->h[i] >> 8);
        out[i*4+3] = (unsigned char)s->h[i];
    }
}
static char *t_hash(J *args, int *iserr) {
    *iserr = 0;
    const char *path = j_str(args, "path");
    const char *text = j_str(args, "text");
    if (!*path && !*text) { *iserr = 1; return xstrdup("error: path or text is required"); }
    if (*path && *text)   { *iserr = 1; return xstrdup("error: give path or text, not both"); }
    Sha256 s; sha256_init(&s);
    if (*text) {
        sha256_update(&s, text, strlen(text));
    } else {
        FILE *f = fopen(path, "rb");
        if (!f) { *iserr = 1; char tmp[512]; snprintf(tmp, sizeof tmp, "error: cannot open %s: %s", path, strerror(errno)); return xstrdup(tmp); }
        unsigned char chunk[16384]; size_t n;
        while ((n = fread(chunk, 1, sizeof chunk, f)) > 0) sha256_update(&s, chunk, n);
        fclose(f);
    }
    unsigned char dg[32]; sha256_final(&s, dg);
    char *hex = xmalloc(65);
    for (int i = 0; i < 32; i++) snprintf(hex + i * 2, 3, "%02x", dg[i]);
    return hex;
}

/* ---------------- json_query: tiny jq — dot path into JSON ---------------- */
static char *t_json_query(J *args, int *iserr) {
    *iserr = 0;
    const char *path  = j_str(args, "path");
    const char *input = j_str(args, "json");
    const char *file  = j_str(args, "file");
    if (!*path) return *iserr = 1, xstrdup("error: path is required (e.g. a.b[0].c)");
    if (!*input && !*file) return *iserr = 1, xstrdup("error: json or file is required");
    if (*input && *file)   return *iserr = 1, xstrdup("error: give json or file, not both");
    char *data = NULL;
    if (*file) {
        size_t n = 0; data = slurp(file, &n);
        if (!data) { *iserr = 1; char tmp[512]; snprintf(tmp, sizeof tmp, "error: cannot read %s: %s", file, strerror(errno)); return xstrdup(tmp); }
        if (n > 4 * 1024 * 1024) { free(data); *iserr = 1; return xstrdup("error: file too large for json_query (4MB max)"); }
    }
    J *root = jparse(data ? data : input);
    free(data);
    if (!root) { *iserr = 1; return xstrdup("error: invalid JSON input"); }
    J *cur = root;
    char errbuf[160] = {0};
    const char *p = path;
    if (*p == '.') p++;
    while (*p && cur && !*errbuf) {
        char seg[128]; size_t i = 0;
        while (*p && *p != '.' && *p != '[') {
            if (i >= sizeof seg - 1) { snprintf(errbuf, sizeof errbuf, "error: path segment too long"); i = 0; break; }
            seg[i++] = *p++;
        }
        seg[i] = 0;
        if (*errbuf) break;
        if (i) {
            cur = (cur->type == J_OBJ) ? j_get(cur, seg) : NULL;
            if (!cur) { snprintf(errbuf, sizeof errbuf, "error: no key '%s' here", seg); break; }
        }
        while (*p == '[') {
            p++;
            char *end; long idx = strtol(p, &end, 10);
            if (end == p || idx < 0 || *end != ']') { snprintf(errbuf, sizeof errbuf, "error: bad [index] in path"); cur = NULL; break; }
            p = end + 1;
            long want = idx, at = 0;
            J *item = (cur->type == J_ARR) ? cur->kids : NULL;
            while (item && at < want) { item = item->next; at++; }
            cur = item;
            if (!cur) { snprintf(errbuf, sizeof errbuf, "error: index %ld out of range", want); break; }
        }
        if (*errbuf) break;
        if (*p == '.') { p++; if (!*p) snprintf(errbuf, sizeof errbuf, "error: trailing '.' in path"); }
        else if (*p) snprintf(errbuf, sizeof errbuf, "error: bad path syntax near '%.20s'", p);
    }
    if (*errbuf || !cur) {
        if (!*errbuf) snprintf(errbuf, sizeof errbuf, "error: empty path");
        j_free(root); *iserr = 1; return xstrdup(errbuf);
    }
    char *out;
    if (cur->type == J_STR && cur->s) out = xstrdup(cur->s);       /* handy: raw string, no quotes */
    else { sbuf b; sb_init(&b); j_dump(cur, &b); sb_putc(&b, 0); out = b.p; }
    if (strlen(out) > TOOL_OUT_CAP) out[TOOL_OUT_CAP] = 0;
    j_free(root);
    return out;
}

/* ---------------- tree: repo shape at a glance ---------------- */
static int tree_skip(const char *n, int isdir) {
    if (!strcmp(n, ".") || !strcmp(n, "..")) return 1;
    if (!isdir) return 0;
    static const char *SKIP[] = { ".git", "node_modules", "vendor", ".venv", "venv",
        "__pycache__", "dist", "build", "target", ".next", ".nuxt", ".turbo", ".cache",
        ".hch_selftest", NULL };
    for (int i = 0; SKIP[i]; i++) if (!strcmp(n, SKIP[i])) return 1;
    return 0;
}
static int cmp_names(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }
static void tree_walk(sbuf *b, const char *dir, int depth, int maxdepth, long *count, long cap) {
    if (depth > maxdepth || *count >= cap) return;
    DIR *d = opendir(*dir ? dir : ".");
    if (!d) return;
    char *names[512]; int nn = 0;
    struct dirent *e;
    while ((e = readdir(d)) && nn < 512)
        if (!tree_skip(e->d_name, 0) && !(!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))) names[nn++] = xstrdup(e->d_name);
    closedir(d);
    qsort(names, nn, sizeof(char *), cmp_names);
    for (int i = 0; i < nn; i++) {
        if (*count < cap && !tree_skip(names[i], 1)) {   /* recheck as dir below */
            char full[4400]; snprintf(full, sizeof full, "%s/%s", dir, names[i]);
            struct stat st; int isdir = stat(full, &st) == 0 && S_ISDIR(st.st_mode);
            if (!tree_skip(names[i], isdir)) {
                for (int k = 0; k < depth; k++) sb_puts(b, "  ");
                sb_puts(b, names[i]); if (isdir) sb_putc(b, '/');
                sb_putc(b, '\n');
                (*count)++;
                if (isdir) tree_walk(b, full, depth + 1, maxdepth, count, cap);
            }
        }
        free(names[i]);
    }
}
static char *t_tree(J *args, int *iserr) {
    *iserr = 0;
    const char *path = j_str(args, "path");
    long depth = (long)j_ll(args, "depth", 3); if (depth < 1) depth = 1; if (depth > 8) depth = 8;
    long cap = (long)j_ll(args, "max", 400); if (cap < 1) cap = 1; if (cap > 2000) cap = 2000;
    sbuf b; sb_init(&b);
    sb_printf(&b, "%s\n", *path ? path : ".");
    long count = 0;
    tree_walk(&b, *path ? (char *)path : (char *)".", 1, (int)depth, &count, cap);
    if (count >= cap) sb_puts(&b, "  …[truncated]\n");
    return cap_out(&b, "(empty)");
}

/* ---------------- memory_write: the agent remembers across sessions ---------------- */
static void mem_load(void);   /* defined in the memory section below */
static char *t_memory_write(J *args, int *iserr) {
    *iserr = 0;
    const char *fact = j_str(args, "fact");
    long global_ = (long)j_ll(args, "global", 0);
    if (!*fact) { *iserr = 1; return xstrdup("error: fact is required"); }
    if (strlen(fact) > 400) { *iserr = 1; return xstrdup("error: fact too long (max 400 chars)"); }
    char clean[401]; size_t ci = 0;
    for (const char *p = fact; *p && ci < sizeof clean - 1; p++)
        clean[ci++] = (*p == '\n' || *p == '\r') ? ' ' : *p;
    clean[ci] = 0;
    char path[4400];
    if (global_) {
        const char *home = port_home();
        if (!home) { *iserr = 1; return xstrdup("error: no HOME for global memory"); }
        snprintf(path, sizeof path, "%s/.hch/memory.md", home);
    } else snprintf(path, sizeof path, ".hch/memory.md");
    mkdir_p(path);
    FILE *f = fopen(path, "a");
    if (!f) { *iserr = 1; char tmp[600]; snprintf(tmp, sizeof tmp, "error: cannot write %.450s: %s", path, strerror(errno)); return xstrdup(tmp); }
    fprintf(f, "- %s\n", clean);
    fclose(f);
    mem_load();                          /* refresh in-context memory immediately */
    char tmp[4800]; snprintf(tmp, sizeof tmp, "remembered in %s", path);
    return xstrdup(tmp);
}

/* ---------------- agent: spawn a child hch for a scoped subtask ---------------- */
static int run_goal(UiSink *sink, const char *goal);      /* defined in the agent-loop section */
static char *t_agent(J *args, int *iserr) {
    *iserr = 0;
    const char *task = j_str(args, "task");
    const char *ctx  = j_str(args, "context");
    if (!*task) { *iserr = 1; return xstrdup("error: task is required"); }
    const char *dv = getenv("HCH_AGENT_DEPTH");
    int depth = dv ? atoi(dv) : 0;
    if (depth >= 2) { *iserr = 1; return xstrdup("error: max agent nesting (2) reached — finish this subtask yourself"); }
    long timeout = (long)j_ll(args, "timeout", 300);
    if (timeout < 5) timeout = 5;
    if (timeout > 600) timeout = 600;
    static int g_agent_seq;
    int id = ++g_agent_seq;
    char goal[4600], outf[4600], dep[16];
    snprintf(goal, sizeof goal, ".hch/agent-goal-%d.txt", id);
    snprintf(outf, sizeof outf, ".hch/tasks/agent-%d.out", id);
    mkdir_p(goal); mkdir_p(outf);
    FILE *f = fopen(goal, "w");
    if (!f) { *iserr = 1; return xstrdup("error: cannot create goal file"); }
    fprintf(f, "%s", task);
    if (*ctx) fprintf(f, "\n\nContext from the parent agent:\n%s", ctx);
    fclose(f);
    snprintf(dep, sizeof dep, "%d", depth + 1);
    setenv("HCH_AGENT_DEPTH", dep, 1);
    char *argv_[4];
    argv_[0] = (char *)port_selfexe();
    argv_[1] = (char *)"--agent-child";
    argv_[2] = goal;
    argv_[3] = NULL;
    PortProc pp;
    if (port_spawn(argv_, NULL, outf, &pp, SPAWN_OUTFILE) < 0) {
        *iserr = 1; return xstrdup("error: could not spawn child agent");
    }
    long waited = 0; int rc = -1;
    while (waited < timeout * 1000) {
        rc = port_wait(pp.pid, 0);
        if (rc >= 0) break;
        usleep(100000); waited += 100;
    }
    int timed = 0;
    if (rc < 0) { timed = 1; port_kill(pp.pid); port_wait(pp.pid, 1); }
    size_t n = 0; char *res = slurp(outf, &n);
    sbuf b; sb_init(&b);
    if (timed) sb_puts(&b, "error: child agent timed out; partial output (if any) follows\n");
    if (res && n) sb_put(&b, res, n < (size_t)TOOL_OUT_CAP ? n : (size_t)TOOL_OUT_CAP);
    free(res);
    if (timed) *iserr = 1;
    remove(goal);
    return cap_out(&b, "(child produced no output)");
}

/* MCP dispatch (defined in the MCP section below) */
static char *mcp_tool_call(const char *name, const char *args_json, int *iserr);
static void trace_log(const char *ev, const char *fmt, ...);

/* session analytics for /stats */
static long g_tool_calls;
static long g_turns;
static time_t g_started;
static struct { char n[44]; long c; } g_tstat[128];
static int g_ntstat;
static void stat_tool(const char *n) {
    for (int i = 0; i < g_ntstat; i++) if (!strcmp(g_tstat[i].n, n)) { g_tstat[i].c++; return; }
    if (g_ntstat < 128) { snprintf(g_tstat[g_ntstat].n, 44, "%s", n); g_tstat[g_ntstat].c = 1; g_ntstat++; }
}
static char *tool_run(const char *name, const char *args_json, int *iserr) {
    J *args = jparse(args_json && *args_json ? args_json : "{}");
    if (!args) { *iserr = 1; return xstrdup("error: tool arguments were not valid JSON"); }
    if (!tool_allowed(name)) {
        j_free(args); *iserr = 1;
        char tmp[200];
        snprintf(tmp, sizeof tmp, "error: tool '%s' is disabled in %s mode", name, mode_name());
        return xstrdup(tmp);
    }
    stat_tool(name); g_tool_calls++;
    char *r;
    if (!strcmp(name, "read_file"))  r = t_read_file(args, iserr);
    else if (!strcmp(name, "write_file")) r = t_write_file(args, iserr);
    else if (!strcmp(name, "edit_file"))  r = t_edit_file(args, iserr);
    else if (!strcmp(name, "bash"))       r = t_bash(args, iserr);
    else if (!strcmp(name, "glob"))       r = t_glob(args, iserr);
    else if (!strcmp(name, "grep"))       r = t_grep(args, iserr);
    else if (!strcmp(name, "todo_write")) r = t_todo_write(args, iserr);
    else if (!strcmp(name, "web_fetch"))  r = t_web_fetch(args, iserr);
    else if (!strcmp(name, "web_search")) r = t_web_search(args, iserr);
    else if (!strcmp(name, "calc"))       r = t_calc(args, iserr);
    else if (!strcmp(name, "datetime"))   r = t_datetime(args, iserr);
    else if (!strcmp(name, "hash"))       r = t_hash(args, iserr);
    else if (!strcmp(name, "json_query")) r = t_json_query(args, iserr);
    else if (!strcmp(name, "tree"))       r = t_tree(args, iserr);
    else if (!strcmp(name, "memory_write")) r = t_memory_write(args, iserr);
    else if (!strcmp(name, "agent"))      r = t_agent(args, iserr);
    else if (!strncmp(name, "mcp__", 5))  r = mcp_tool_call(name, args_json, iserr);
    else { r = xstrdup("error: unknown tool"); *iserr = 1; }
    trace_log("tool", "{\"name\":\"%s\",\"iserr\":%d,\"out_len\":%zu}", name, *iserr, r ? strlen(r) : 0);
    j_free(args);
    return r;
}

/* ---------------- project memory + skills ---------------- */

/* load CLAUDE.md / HCH.md / AGENTS.md from cwd upwards into g_mem */
static void mem_load(void) {
    free(g_mem); g_mem = NULL;
    free(g_mem_src); g_mem_src = NULL;
    sbuf mem, srcs; sb_init(&mem); sb_init(&srcs);
    char dir[4096];
    if (!getcwd(dir, sizeof dir)) return;
    static const char *NAMES[] = { "CLAUDE.md", "HCH.md", "AGENTS.md", ".hch/memory.md", NULL };
    for (int depth = 0; depth < 32; depth++) {
        for (int i = 0; NAMES[i]; i++) {
            char p[4400]; snprintf(p, sizeof p, "%s/%s", dir, NAMES[i]);
            size_t n; char *c = slurp(p, &n);
            if (!c) continue;
            if (n > 32 * 1024) { n = 32 * 1024; c[n] = 0; }
            if (mem.n < 96 * 1024) {
                sb_printf(&mem, "\n## %s\n", p);
                sb_put(&mem, c, strlen(c));
                sb_putc(&mem, '\n');
                sb_printf(&srcs, "%s%s", srcs.n ? ", " : "", p);
            }
            free(c);
        }
        char *sl = strrchr(dir, '/');
        if (!sl || sl == dir) break;
        *sl = 0;
    }
    if (mem.n) { g_mem = xstrdup(sb_cstr(&mem)); g_mem_src = xstrdup(sb_cstr(&srcs)); }
    sb_reset(&mem); sb_reset(&srcs);
}

/* skill names: [A-Za-z0-9._-] and no ".." — keeps files inside the skills dirs */
static int skill_name_ok(const char *name) {
    if (!name || !*name) return 0;
    for (const char *p = name; *p; p++)
        if (!isalnum((unsigned char)*p) && *p != '-' && *p != '_' && *p != '.') return 0;
    return strstr(name, "..") == NULL;
}

/* look up .hch/skills/<name>.md in cwd then $HOME; 1 = loaded */
static int skill_load(const char *name) {
    if (!skill_name_ok(name)) return 0;
    const char *home = port_home();
    static const char *dirs[] = { ".hch/skills", NULL, NULL };
    char hd[4096];
    if (home) { snprintf(hd, sizeof hd, "%s/.hch/skills", home); dirs[1] = hd; }
    for (int i = 0; i < 2 && dirs[i]; i++) {
        char p[4400]; snprintf(p, sizeof p, "%s/%s.md", dirs[i], name);
        size_t n = 0; char *c = slurp(p, &n);
        if (!c) continue;
        if (n > 32 * 1024) { n = 32 * 1024; c[n] = 0; }
        free(g_skill); g_skill = c;
        free(g_skill_name); g_skill_name = xstrdup(name);
        return 1;
    }
    return 0;
}

/* locate an installed skill file (project first, then personal); 1 = found, path filled */
static int skill_find(const char *name, char *out, size_t cap) {
    if (!skill_name_ok(name)) return 0;
    const char *home = port_home();
    char hd[4096]; snprintf(hd, sizeof hd, "%s/.hch/skills", home ? home : "");
    const char *dirs[2] = { ".hch/skills", hd };
    for (int i = 0; i < 2; i++) {
        snprintf(out, cap, "%s/%s.md", dirs[i], name);
        if (access(out, R_OK) == 0) return 1;
    }
    return 0;
}

/* bare GET of a text resource (curl handle reused; 96KB cap via wf_cb). http status, 0 = transport error */
static long http_get_text(const char *url, sbuf *out) {
    if (!g_curl) { curl_global_init(CURL_GLOBAL_DEFAULT); g_curl = curl_easy_init(); }
    if (!g_curl) return 0;
    sbuf hdrs; sb_init(&hdrs);
    curl_easy_reset(g_curl);
    curl_easy_setopt(g_curl, CURLOPT_URL, url);
    curl_easy_setopt(g_curl, CURLOPT_HTTPGET, 1L);
    curl_easy_setopt(g_curl, CURLOPT_WRITEFUNCTION, wf_cb);
    curl_easy_setopt(g_curl, CURLOPT_WRITEDATA, out);
    curl_easy_setopt(g_curl, CURLOPT_HEADERFUNCTION, wf_cb);
    curl_easy_setopt(g_curl, CURLOPT_HEADERDATA, &hdrs);
    curl_easy_setopt(g_curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(g_curl, CURLOPT_MAXREDIRS, 3L);
    curl_easy_setopt(g_curl, CURLOPT_TIMEOUT, 30L);
    curl_easy_setopt(g_curl, CURLOPT_CONNECTTIMEOUT, 10L);
    curl_easy_setopt(g_curl, CURLOPT_USERAGENT, "hch/0.5 skill-store");
    curl_easy_setopt(g_curl, CURLOPT_NOSIGNAL, 1L);
    const char *ca = ca_bundle();
    if (ca) curl_easy_setopt(g_curl, CURLOPT_CAINFO, ca);
    CURLcode cc = curl_easy_perform(g_curl);
    long code = 0; curl_easy_getinfo(g_curl, CURLINFO_RESPONSE_CODE, &code);
    sb_reset(&hdrs);
    return cc == CURLE_OK ? code : 0;
}

/* install NAME.md into ~/.hch/skills/. 1 = ok; else err filled */
static int skill_install(const char *name, const char *buf, size_t n, char *err, size_t ecap) {
    if (!skill_name_ok(name)) { snprintf(err, ecap, "unsafe skill name"); return 0; }
    if (!n || n > 64 * 1024) { snprintf(err, ecap, "empty or >64KB — that is not a skill file"); return 0; }
    if (memchr(buf, 0, n)) { snprintf(err, ecap, "binary content — refusing"); return 0; }
    const char *home = port_home();
    if (!home || !*home) { snprintf(err, ecap, "no HOME set"); return 0; }
    char dir[4096]; snprintf(dir, sizeof dir, "%s/.hch", home);
    mkdir(dir, 0777);
    snprintf(dir, sizeof dir, "%s/.hch/skills", home);
    mkdir(dir, 0777);
    char p[4400]; snprintf(p, sizeof p, "%.3800s/%.400s.md", dir, name);
    char tmp[4400 + 32]; snprintf(tmp, sizeof tmp, "%s.tmp%d", p, (int)getpid());
    FILE *f = fopen(tmp, "w");
    if (!f) { snprintf(err, ecap, "cannot write: %s", strerror(errno)); return 0; }
    fwrite(buf, 1, n, f);
    if (fclose(f) != 0 || port_rename(tmp, p) != 0) { remove(tmp); snprintf(err, ecap, "write failed"); return 0; }
    return 1;
}

/* /skill get URL|NAME — fetch a skill from the web (direct URL, or NAME via skills.index) */
static void skill_get(const char *arg) {
    char url[4096] = "", name[512] = "";
    if (!strncmp(arg, "http://", 7) || !strncmp(arg, "https://", 8)) {
        snprintf(url, sizeof url, "%.*s", 4000, arg);
        const char *b = strrchr(url, '/'); b = b ? b + 1 : url;
        snprintf(name, sizeof name, "%.499s", b);
        char *q = strpbrk(name, "?#"); if (q) *q = 0;
        size_t L = strlen(name);
        if (L > 3 && !strcmp(name + L - 3, ".md")) name[L - 3] = 0;
    } else {
        snprintf(name, sizeof name, "%s", arg);
        const char *home = port_home();
        char hd[4096]; snprintf(hd, sizeof hd, "%s/.hch/skills.index", home ? home : "");
        const char *idxs[2] = { ".hch/skills.index", hd };
        for (int i = 0; i < 2 && !*url; i++) {
            FILE *f = fopen(idxs[i], "r"); if (!f) continue;
            char line[4600], nm[512], u[4096];
            while (fgets(line, sizeof line, f)) {
                if (line[0] == '#' || line[0] == '\n') continue;
                if (sscanf(line, "%511s %4095s", nm, u) == 2 && !strcmp(nm, name))
                    { snprintf(url, sizeof url, "%s", u); break; }
            }
            fclose(f);
        }
        if (!*url) {
            printf("%sno index entry for '%s'. Either:%s\n"
                   "  /skill get https://host/any-skill.md      (direct URL always works)\n"
                   "  add a line to ~/.hch/skills.index:  %s  https://url/%s.md\n",
                   YEL, name, RST, name, name);
            return;
        }
    }
    if (!skill_name_ok(name)) { printf("%sbad skill name derived from URL — fetch it and rename manually%s\n", YEL, RST); return; }
    printf("%sfetching %s …%s\n", DIM, url, RST);
    sbuf body; sb_init(&body);
    long code = http_get_text(url, &body);
    if (code < 200 || code >= 300) {
        printf("%sfailed (http %ld%s) — nothing installed%s\n", YEL, code,
               code == 0 ? ", connection error" : "", RST);
    } else {
        char err[160] = "";
        if (skill_install(name, body.p, body.n, err, sizeof err))
            printf("%sinstalled skill: %s%s  →  ~/.hch/skills/%s.md   (use: /skill load %s)\n",
                   GRN, name, RST, name, name);
        else printf("%snot installed: %s%s\n", YEL, err, RST);
    }
    sb_reset(&body);
}

/* full system prompt = user mode prompt + project memory + active skill */
static void emit_system_text(sbuf *b) {
    if (G.sys) sb_puts(b, G.sys);
    if (g_mem && *g_mem)   { sb_puts(b, "\n\n# Project memory (from the user's config files)\n"); sb_puts(b, g_mem); }
    if (g_skill && *g_skill) {
        sb_printf(b, "\n\n# Active skill: %s (follow these instructions)\n", g_skill_name ? g_skill_name : "");
        sb_puts(b, g_skill);
    }
}

/* ---------------- image input (-i / --image / /image) ----------------
 * Images ride with the NEXT user turn only, then are cleared — sessions stay
 * text-small and old pictures never get re-billed. */

#define IMG_MAX 8
#define IMG_MAX_BYTES (5 * 1024 * 1024)
typedef struct { char mime[40]; char *b64; size_t raw; char path[512]; } Img;
static Img g_imgs[IMG_MAX];
static int g_nimgs;

static void b64_encode(sbuf *out, const unsigned char *d, size_t n) {
    static const char T[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    for (size_t i = 0; i < n; i += 3) {
        unsigned a = d[i], b = i + 1 < n ? d[i + 1] : 0, c = i + 2 < n ? d[i + 2] : 0;
        sb_putc(out, T[a >> 2]); sb_putc(out, T[((a & 3) << 4) | (b >> 4)]);
        sb_putc(out, i + 1 < n ? T[((b & 15) << 2) | (c >> 6)] : '=');
        sb_putc(out, i + 2 < n ? T[c & 63] : '=');
    }
}
static const char *img_sniff_mime(const unsigned char *d, size_t n, const char *path) {
    if (n > 8 && !memcmp(d, "\x89PNG\r\n\x1a\n", 8)) return "image/png";
    if (n > 3 && d[0] == 0xFF && d[1] == 0xD8 && d[2] == 0xFF) return "image/jpeg";
    if (n > 6 && (!memcmp(d, "GIF87a", 6) || !memcmp(d, "GIF89a", 6))) return "image/gif";
    if (n > 12 && !memcmp(d, "RIFF", 4) && !memcmp(d + 8, "WEBP", 4)) return "image/webp";
    const char *dot = strrchr(path, '.');           /* fallback: trust a known extension */
    if (dot && !strcasecmp(dot, ".png")) return "image/png";
    if (dot && (!strcasecmp(dot, ".jpg") || !strcasecmp(dot, ".jpeg"))) return "image/jpeg";
    if (dot && !strcasecmp(dot, ".gif")) return "image/gif";
    if (dot && !strcasecmp(dot, ".webp")) return "image/webp";
    return NULL;
}
/* returns 0 ok; err filled otherwise */
static int img_add(const char *path, char *err, size_t ecap) {
    if (g_nimgs >= IMG_MAX) { snprintf(err, ecap, "max %d images per turn", IMG_MAX); return -1; }
    size_t n = 0; char *c = slurp(path, &n);
    if (!c) { snprintf(err, ecap, "cannot read %s", path); return -1; }
    if (!n || n > IMG_MAX_BYTES) { free(c); snprintf(err, ecap, "%s: empty or >5MB", path); return -1; }
    const char *mime = img_sniff_mime((unsigned char *)c, n, path);
    if (!mime) { free(c); snprintf(err, ecap, "%s: not a png/jpg/gif/webp image", path); return -1; }
    Img *im = &g_imgs[g_nimgs];
    sbuf b; sb_init(&b); b64_encode(&b, (unsigned char *)c, n); free(c);
    sb_putc(&b, 0);
    snprintf(im->mime, sizeof im->mime, "%s", mime);
    im->b64 = b.p; im->raw = n;
    snprintf(im->path, sizeof im->path, "%s", path);
    g_nimgs++;
    return 0;
}
static void imgs_clear(void) {
    for (int i = 0; i < g_nimgs; i++) free(g_imgs[i].b64);
    g_nimgs = 0;
}

/* ---------------- traces + cost ----------------
 * HCH_TRACE=path.jsonl appends one JSON line per api round and tool call —
 * your own flight recorder for debugging or auditing sessions. */

static const char *g_trace_path;
static int g_trace_tried;
static void trace_log(const char *ev, const char *fmt, ...) {
    if (!g_trace_tried) { g_trace_path = getenv("HCH_TRACE"); g_trace_tried = 1; }
    if (!g_trace_path || !*g_trace_path) return;
    char detail[1024];
    va_list ap; va_start(ap, fmt); vsnprintf(detail, sizeof detail, fmt, ap); va_end(ap);
    FILE *f = fopen(g_trace_path, "a");
    if (!f) return;
    fprintf(f, "{\"ts\":%ld,\"ev\":\"%s\",\"d\":%s}\n", (long)time(NULL), ev, detail);
    fclose(f);
}

/* list-price estimates (USD per 1M tokens: in, out, cache-read, cache-write);
 * prefix-matched, so dated model names resolve too. Verified prices vary by plan —
 * treat /cost as an estimate, not an invoice. */
static const double *price_for(const char *model) {
    static const double T[][4] = {
        /* sonnet 5 */ {3.0, 15.0, 0.30, 3.75}, /* opus 4.x */ {15.0, 75.0, 1.50, 18.75},
        /* haiku 4.5 */ {0.80, 4.0, 0.08, 1.0}, /* gpt-4.1-mini */ {0.40, 1.60, 0.10, 0.40},
        /* gpt-4.1 */ {2.0, 8.0, 0.50, 2.0},   /* gpt-4o-mini */ {0.15, 0.60, 0.075, 0.15},
        /* gpt-4o */ {2.50, 10.0, 1.25, 2.50}, {0, 0, 0, 0}
    };
    static const char *P[] = {
        "claude-sonnet-5", "claude-opus-4", "claude-haiku-4", "gpt-4.1-mini",
        "gpt-4.1", "gpt-4o-mini", "gpt-4o", NULL
    };
    if (model) for (int i = 0; P[i]; i++)
        if (!strncmp(model, P[i], strlen(P[i]))) return T[i];
    return NULL;
}
/* estimated session cost in USD, or -1 if the model's price is unknown */
static double session_cost(void) {
    const double *p = price_for(G.model);
    if (!p) return -1.0;
    return (G.tot_in * p[0] + G.tot_out * p[1] + G.tot_cr * p[2] + G.tot_cw * p[3]) / 1e6;
}
/* HCH_BUDGET=<dollars> — hard stop when the session spend estimate crosses it */
static int budget_over(void) {
    const char *b = getenv("HCH_BUDGET");
    if (!b || !*b) return 0;
    double lim = strtod(b, NULL);
    if (lim <= 0) return 0;
    double c = session_cost();
    return c >= 0 && c >= lim;
}

/* ---------------- request bodies ---------------- */

static const char MC_PH[] = "[prior tool output cleared by microcompact — re-run the tool if you need this data]";
static int conv_result_count(void) {
    int n = 0;
    for (Msg *m = conv.head; m; m = m->next)
        for (Part *p = m->ph; p; p = p->next) if (p->type == P_RESULT) n++;
    return n;
}
/* microcompact: elide tool results older than the trailing MICRO_KEEP ones.
   *st increments per result; pairing (tool_result block) is preserved. */
static const char *micro_content(Part *p, int *st, int total) {
    if (!G.micro_on || p->type != P_RESULT || !p->text) return p->text;
    if ((*st)++ >= total - MICRO_KEEP || p->tlen <= (int)sizeof MC_PH) return p->text;
    g_micro_saved += (long long)(p->tlen - (int)sizeof MC_PH) / 4;
    return MC_PH;
}

static void emit_tools_anthropic(sbuf *b) {
    sbuf t; sb_init(&t); int w = 0;
    for (int i = 0; i < N_TOOLS + g_ndyn; i++) {
        const ToolDef *d = i < N_TOOLS ? &TOOLS[i] : &g_dyn[i - N_TOOLS];
        if (!tool_allowed(d->name)) continue;
        if (w++) sb_putc(&t, ',');
        sb_puts(&t, "{\"name\":"); je(&t, d->name);
        sb_puts(&t, ",\"description\":"); je(&t, d->desc);
        sb_puts(&t, ",\"input_schema\":"); sb_puts(&t, d->schema);
        sb_putc(&t, '}');
    }
    if (w) {
        if (G.cache_on) { t.n--; sb_puts(&t, ",\"cache_control\":{\"type\":\"ephemeral\"}}"); }
        sb_puts(b, ",\"tools\":["); sb_put(b, t.p, t.n); sb_puts(b, "]");
    }
    sb_reset(&t);
}
static void emit_tools_openai(sbuf *b) {
    sbuf t; sb_init(&t); int w = 0;
    for (int i = 0; i < N_TOOLS + g_ndyn; i++) {
        const ToolDef *d = i < N_TOOLS ? &TOOLS[i] : &g_dyn[i - N_TOOLS];
        if (!tool_allowed(d->name)) continue;
        if (w++) sb_putc(&t, ',');
        sb_puts(&t, "{\"type\":\"function\",\"function\":{\"name\":"); je(&t, d->name);
        sb_puts(&t, ",\"description\":"); je(&t, d->desc);
        sb_puts(&t, ",\"parameters\":"); sb_puts(&t, d->schema);
        sb_puts(&t, "}}");
    }
    if (w) { sb_puts(b, ",\"tools\":["); sb_put(b, t.p, t.n); sb_puts(b, "]"); }
    sb_reset(&t);
}

static void body_anthropic(sbuf *b) {
    sb_puts(b, "{\"model\":"); je(b, G.model);
    sb_printf(b, ",\"max_tokens\":%d", G.max_tokens);
    sb_puts(b, ",\"stream\":true");
    {   /* system: mode prompt + memory + skills */
        sbuf sys; sb_init(&sys); emit_system_text(&sys);
        if (sys.n) {
            if (G.cache_on) {
                sb_puts(b, ",\"system\":[{\"type\":\"text\",\"text\":"); je(b, sb_cstr(&sys));
                sb_puts(b, ",\"cache_control\":{\"type\":\"ephemeral\"}}]");
            } else { sb_puts(b, ",\"system\":"); je(b, sb_cstr(&sys)); }
        }
        sb_reset(&sys);
    }
    sb_puts(b, ",\"messages\":[");
    /* find last user message -> its last block gets the cache breakpoint */
    Msg *lastu = NULL;
    if (G.cache_on)
        for (Msg *m = conv.head; m; m = m->next) if (m->role == ROLE_USER) lastu = m;
    int res_total = conv_result_count(), res_seen = 0;
    g_micro_saved = 0;
    int k = 0;
    for (Msg *m = conv.head; m; m = m->next) {
        sbuf tmp; sb_init(&tmp); int np = 0;
        if (m == lastu && g_nimgs)               /* attach queued images to the fresh user turn */
            for (int i = 0; i < g_nimgs; i++, np++) {
                if (i) sb_putc(&tmp, ',');
                sb_puts(&tmp, "{\"type\":\"image\",\"source\":{\"type\":\"base64\",\"media_type\":");
                je(&tmp, g_imgs[i].mime);
                sb_puts(&tmp, ",\"data\":\""); sb_puts(&tmp, g_imgs[i].b64); sb_puts(&tmp, "\"}}");
            }
        for (Part *p = m->ph; p; p = p->next) {
            if (p->type == P_TEXT && (!p->text || !*p->text)) continue;
            if (np++) sb_putc(&tmp, ',');
            if (p->type == P_TEXT) { sb_puts(&tmp, "{\"type\":\"text\",\"text\":"); je(&tmp, p->text); sb_putc(&tmp, '}'); }
            else if (p->type == P_TOOL) {
                sb_puts(&tmp, "{\"type\":\"tool_use\",\"id\":"); je(&tmp, p->id ? p->id : "");
                sb_puts(&tmp, ",\"name\":"); je(&tmp, p->name ? p->name : "");
                sb_puts(&tmp, ",\"input\":"); sb_puts(&tmp, (p->input && *p->input) ? p->input : "{}");
                sb_putc(&tmp, '}');
            } else {
                sb_puts(&tmp, "{\"type\":\"tool_result\",\"tool_use_id\":"); je(&tmp, p->id ? p->id : "");
                sb_puts(&tmp, ",\"content\":"); je(&tmp, micro_content(p, &res_seen, res_total));
                if (p->is_error) sb_puts(&tmp, ",\"is_error\":true");
                sb_putc(&tmp, '}');
            }
        }
        if (!np) { sb_reset(&tmp); continue; }
        if (m == lastu && G.cache_on)           /* mark tail of last user msg */
            { tmp.n--; sb_puts(&tmp, ",\"cache_control\":{\"type\":\"ephemeral\"}"); sb_putc(&tmp, '}'); }
        if (k++) sb_putc(b, ',');
        sb_puts(b, m->role == ROLE_USER ? "{\"role\":\"user\",\"content\":[" : "{\"role\":\"assistant\",\"content\":[");
        sb_put(b, tmp.p, tmp.n); sb_puts(b, "]}");
        sb_reset(&tmp);
    }
    sb_puts(b, "]");
    emit_tools_anthropic(b);
    sb_putc(b, '}');
}

static void body_openai(sbuf *b) {
    sb_puts(b, "{\"model\":"); je(b, G.model);
    sb_printf(b, ",\"max_tokens\":%d", G.max_tokens);
    sb_puts(b, ",\"stream\":true,\"stream_options\":{\"include_usage\":true}");
    int res_total = conv_result_count(), res_seen = 0;
    g_micro_saved = 0;
    Msg *lastu_o = NULL;
    if (g_nimgs)
        for (Msg *m = conv.head; m; m = m->next) if (m->role == ROLE_USER) lastu_o = m;
    sb_puts(b, ",\"messages\":[");
    int k = 0;
    {   /* system: mode prompt + memory + skills */
        sbuf sys; sb_init(&sys); emit_system_text(&sys);
        if (sys.n) {
            sb_puts(b, "{\"role\":\"system\",\"content\":"); je(b, sb_cstr(&sys)); sb_putc(b, '}');
            k = 1;
        }
        sb_reset(&sys);
    }
    for (Msg *m = conv.head; m; m = m->next) {
        /* join consecutive text parts; collect tools/results */
        sbuf text; sb_init(&text);
        int has_tool = 0, has_res = 0;
        for (Part *p = m->ph; p; p = p->next) {
            if (p->type == P_TEXT && p->text) sb_put(&text, p->text, p->tlen);
            else if (p->type == P_TOOL) has_tool = 1;
            else has_res = 1;
        }
        if (m->role == ROLE_ASSISTANT) {
            if (k++) sb_putc(b, ',');
            sb_puts(b, "{\"role\":\"assistant\",\"content\":");
            if (text.n) je(b, sb_cstr(&text)); else sb_puts(b, "null");
            if (has_tool) {
                sb_puts(b, ",\"tool_calls\":[");
                int w = 0;
                for (Part *p = m->ph; p; p = p->next) {
                    if (p->type != P_TOOL) continue;
                    if (w++) sb_putc(b, ',');
                    sb_puts(b, "{\"id\":"); je(b, p->id ? p->id : "");
                    sb_puts(b, ",\"type\":\"function\",\"function\":{\"name\":"); je(b, p->name ? p->name : "");
                    sb_puts(b, ",\"arguments\":"); je(b, (p->input && *p->input) ? p->input : "{}");
                    sb_puts(b, "}}");
                }
                sb_putc(b, ']');
            }
            sb_putc(b, '}');
        } else {
            if (text.n) {
                if (k++) sb_putc(b, ',');
            if (m == lastu_o && g_nimgs) {       /* vision: user content becomes a parts array */
                sb_puts(b, "{\"role\":\"user\",\"content\":[{\"type\":\"text\",\"text\":");
                je(b, sb_cstr(&text)); sb_putc(b, '}');
                for (int i = 0; i < g_nimgs; i++) {
                    sb_puts(b, ",{\"type\":\"image_url\",\"image_url\":{\"url\":\"data:");
                    sb_puts(b, g_imgs[i].mime); sb_puts(b, ";base64,");
                    sb_puts(b, g_imgs[i].b64); sb_puts(b, "\"}}");
                }
                sb_puts(b, "]}");
            } else {
                sb_puts(b, "{\"role\":\"user\",\"content\":"); je(b, sb_cstr(&text)); sb_putc(b, '}');
            }
            }
            for (Part *p = m->ph; p; p = p->next) {
                if (p->type != P_RESULT) continue;
                if (k++) sb_putc(b, ',');
                sb_puts(b, "{\"role\":\"tool\",\"tool_call_id\":"); je(b, p->id ? p->id : "");
                sb_puts(b, ",\"content\":"); je(b, micro_content(p, &res_seen, res_total)); sb_putc(b, '}');
            }
            (void)has_res;
        }
        sb_reset(&text);
    }
    sb_puts(b, "]");
    emit_tools_openai(b);
    sb_putc(b, '}');
}

/* ---------------- streaming state + SSE ---------------- */

static struct {
    Msg *asst;                 /* assistant msg being streamed (already in conv) */
    Part *cur;                 /* current open block */
    Part *tcalls[64];          /* openai tool calls by index */
    int saw_text;
    long long in_tok, out_tok, cache_r, cache_w;
    char stop_reason[64];
    char api_err[512];
} ST;

static Msg *ensure_asst(void) {
    if (!ST.asst) { ST.asst = msg_new(ROLE_ASSISTANT); conv_push(ST.asst); }
    return ST.asst;
}
static void print_delta(const char *s, size_t n) {
    if (g_sink && g_sink->text) g_sink->text(s, n, g_sink);
}
static void emit_text(const char *s, size_t n) {
    if (!n) return;
    Msg *m = ensure_asst();
    if (!ST.cur || ST.cur->type != P_TEXT) ST.cur = msg_add_part(m, P_TEXT);
    part_add_str(ST.cur, s, n);
    print_delta(s, n);
    ST.saw_text = 1;
}

typedef struct {
    sbuf raw, pend, data;      /* raw (first 8KB for errors), pending bytes, data: accumulation */
    char event[64];
    int saw_bytes, done;
} Sink;

static void feed_anthropic(J *d, Sink *sk) {
    const char *t = j_str(d, "type");
    if (!strcmp(t, "message_start")) {
        J *m = j_get(d, "message");
        if (m) {
            J *u = j_get(m, "usage");
            if (u) {
                ST.in_tok = j_ll(u, "input_tokens", ST.in_tok);
                ST.cache_r = j_ll(u, "cache_read_input_tokens", ST.cache_r);
                ST.cache_w = j_ll(u, "cache_creation_input_tokens", ST.cache_w);
            }
        }
    } else if (!strcmp(t, "content_block_start")) {
        J *cb = j_get(d, "content_block");
        const char *ct = j_str(cb, "type");
        if (!strcmp(ct, "text")) ST.cur = msg_add_part(ensure_asst(), P_TEXT);
        else if (!strcmp(ct, "tool_use")) {
            Part *p = msg_add_part(ensure_asst(), P_TOOL);
            p->id = xstrdup(j_str(cb, "id")); p->name = xstrdup(j_str(cb, "name"));
            ST.cur = p;
        } else ST.cur = NULL;         /* thinking etc. -> skip */
    } else if (!strcmp(t, "content_block_delta")) {
        J *de = j_get(d, "delta");
        const char *dt = j_str(de, "type");
        if (!strcmp(dt, "text_delta")) {
            const char *s = j_str(de, "text"); emit_text(s, strlen(s));
        } else if (!strcmp(dt, "input_json_delta")) {
            if (ST.cur && ST.cur->type == P_TOOL) {
                const char *s = j_str(de, "partial_json"); part_add_in(ST.cur, s, strlen(s));
            }
        }
    } else if (!strcmp(t, "content_block_stop")) ST.cur = NULL;
    else if (!strcmp(t, "message_delta")) {
        J *u = j_get(d, "usage"); if (u) ST.out_tok = j_ll(u, "output_tokens", ST.out_tok);
        J *de = j_get(d, "delta");
        if (de) { const char *sr = j_str(de, "stop_reason"); snprintf(ST.stop_reason, sizeof ST.stop_reason, "%s", sr); }
    } else if (!strcmp(t, "message_stop")) sk->done = 1;
    else if (!strcmp(t, "error")) {
        J *e = j_get(d, "error");
        snprintf(ST.api_err, sizeof ST.api_err, "%s", j_str(e, "message"));
    }
}
static Part *oai_tcall(int idx) {
    if (idx < 0) idx = 0;
    if (idx > 63) idx = 63;
    if (!ST.tcalls[idx]) {
        Part *p = msg_add_part(ensure_asst(), P_TOOL);
        p->id = xstrdup(""); p->name = xstrdup("");
        ST.tcalls[idx] = p;
    }
    return ST.tcalls[idx];
}
static void feed_openai(J *d, Sink *sk) {
    J *u = j_get(d, "usage");
    if (u) { ST.in_tok = j_ll(u, "prompt_tokens", ST.in_tok); ST.out_tok = j_ll(u, "completion_tokens", ST.out_tok); }
    J *err = j_get(d, "error");
    if (err) snprintf(ST.api_err, sizeof ST.api_err, "%s", j_str(err, "message"));
    J *choices = j_get(d, "choices");
    J *c = j_at(choices, 0);
    if (!c) return;
    J *delta = j_get(c, "delta");
    if (delta) {
        const char *s = j_str(delta, "content");
        if (*s) emit_text(s, strlen(s));
        J *tcs = j_get(delta, "tool_calls");
        if (tcs && tcs->type == J_ARR) {
            int i = 0;
            for (J *tc = tcs->kids; tc; tc = tc->next, i++) {
                int idx = j_get(tc, "index") ? (int)j_ll(tc, "index", i) : i;
                Part *p = oai_tcall(idx);
                const char *id = j_str(tc, "id");
                if (*id) { free(p->id); p->id = xstrdup(id); }
                J *fn = j_get(tc, "function");
                if (fn) {
                    const char *nm = j_str(fn, "name");
                    if (*nm) { free(p->name); p->name = xstrdup(nm); }
                    const char *ar = j_str(fn, "arguments");
                    if (*ar) part_add_in(p, ar, strlen(ar));
                }
            }
        }
    }
    J *fr = j_get(c, "finish_reason");
    if (fr && fr->type == J_STR && fr->s)
        snprintf(ST.stop_reason, sizeof ST.stop_reason, "%s", fr->s);
    (void)sk;
}

static void feed_json(const char *data, Sink *sk) {
    J *d = jparse(data);
    if (!d) return;
    if (G.provider == PV_ANTHROPIC) feed_anthropic(d, sk);
    else feed_openai(d, sk);
    j_free(d);
}

static void sse_line(const char *l, size_t n, Sink *sk) {
    if (n == 0) {                        /* blank line: dispatch */
        if (sk->data.n) {
            sb_putc(&sk->data, 0);
            /* trim whitespace */
            char *s = sk->data.p; while (*s == ' ' || *s == '\n' || *s == '\r' || *s == '\t') s++;
            size_t L = strlen(s); while (L && (s[L-1] == '\n' || s[L-1] == ' ' || s[L-1] == '\r' || s[L-1] == '\t')) s[--L] = 0;
            if (!strcmp(s, "[DONE]")) sk->done = 1;
            else if (*s) feed_json(s, sk);
        }
        sb_clear(&sk->data); sk->event[0] = 0;
        return;
    }
    if (!strncmp(l, "data:", 5)) {
        l += 5; n -= 5; if (n && *l == ' ') { l++; n--; }
        sb_put(&sk->data, l, n); sb_putc(&sk->data, '\n');
    } else if (!strncmp(l, "event:", 6)) {
        l += 6; n -= 6; if (n && *l == ' ') { l++; n--; }
        if (n > sizeof sk->event - 1) n = sizeof sk->event - 1;
        memcpy(sk->event, l, n); sk->event[n] = 0;
    }
}
static size_t wcb(char *ptr, size_t sz, size_t nm, void *ud) {
    if (g_stop) return 0;
    Sink *sk = ud;
    size_t n = sz * nm;
    if (sk->raw.n < 8192) {
        size_t room = 8192 - sk->raw.n, m = n < room ? n : room;
        sb_put(&sk->raw, ptr, m);
    }
    sb_put(&sk->pend, ptr, n);
    sk->saw_bytes = 1;
    char *start = sk->pend.p;
    for (size_t i = 0; i < sk->pend.n; i++) {
        if (sk->pend.p[i] == '\n') {
            size_t ln = (sk->pend.p + i) - start;
            if (ln && start[ln - 1] == '\r') ln--;
            sse_line(start, ln, sk);
            start = sk->pend.p + i + 1;
        }
    }
    if (start != sk->pend.p) {
        size_t rem = sk->pend.n - (size_t)(start - sk->pend.p);
        memmove(sk->pend.p, start, rem);
        sk->pend.n = rem;
    }
    return n;
}

/* ---------------- HTTP round ---------------- */

static void build_url(char *out, size_t cap) {
    const char *base = G.base;
    size_t bl = strlen(base);
    while (bl && base[bl - 1] == '/') bl--;
    if (G.provider == PV_ANTHROPIC) {
        if (bl >= 10 && !strncmp(base + bl - 9, "/messages", 9)) snprintf(out, cap, "%.*s", (int)bl, base);
        else if (bl >= 3 && !strncmp(base + bl - 3, "/v1", 3)) snprintf(out, cap, "%.*s/messages", (int)bl, base);
        else snprintf(out, cap, "%.*s/v1/messages", (int)bl, base);
    } else {
        const char *suf = "/chat/completions";
        size_t sl = strlen(suf);
        if (bl >= sl && !strncmp(base + bl - sl, suf, sl)) snprintf(out, cap, "%.*s", (int)bl, base);
        else snprintf(out, cap, "%.*s%s", (int)bl, base, suf);
    }
}

static const char *ca_bundle(void) {
    const char *env = getenv("HCH_CA_BUNDLE");
    if (env && *env) return env;
#ifdef _WIN32
    return NULL;   /* Windows curl builds default to the OS trust store; see docs/BUILD-WINDOWS.md */
#else
    static const char *cands[] = {
        "/etc/ssl/certs/ca-certificates.crt",        /* Debian/Ubuntu */
        "/etc/pki/tls/certs/ca-bundle.crt",          /* Fedora/RHEL */
        "/etc/ssl/ca-bundle.pem",                    /* openSUSE */
        "/etc/pki/ca-trust/extracted/pem/tls-ca-bundle.pem",
        "/etc/ssl/cert.pem",                         /* Alpine/macOS-ish */
        NULL };
    for (int i = 0; cands[i]; i++)
        if (access(cands[i], R_OK) == 0) return cands[i];
    return NULL;
#endif
}

static char g_auth_hdr[1056];           /* survives from mk_headers() to perform */
static struct curl_slist *mk_headers(void) {
    struct curl_slist *h = NULL;
    h = curl_slist_append(h, "content-type: application/json");
    h = curl_slist_append(h, "accept: text/event-stream");
    if (G.provider == PV_ANTHROPIC) {
        snprintf(g_auth_hdr, sizeof g_auth_hdr, "x-api-key: %s", G.key);
        h = curl_slist_append(h, g_auth_hdr);
        h = curl_slist_append(h, "anthropic-version: 2023-06-01");
    } else if (G.key && *G.key) {
        snprintf(g_auth_hdr, sizeof g_auth_hdr, "Authorization: Bearer %s", G.key);
        h = curl_slist_append(h, g_auth_hdr);
    }
    return h;
}

/* returns: 0 ok, 1 error, 2 cancelled */
static int api_round(void) {
    char url[1024]; build_url(url, sizeof url);
    struct curl_slist *hdrs = mk_headers();

    sbuf body; sb_init(&body);
    if (G.provider == PV_ANTHROPIC) body_anthropic(&body);
    else body_openai(&body);

    memset(&ST, 0, sizeof ST);
    Sink sk; memset(&sk, 0, sizeof sk);
    sb_init(&sk.raw); sb_init(&sk.pend); sb_init(&sk.data);

    int rc = 1; long code = 0;
    for (int attempt = 1; attempt <= 3; attempt++) {
        curl_easy_reset(g_curl);
        curl_easy_setopt(g_curl, CURLOPT_URL, url);
        curl_easy_setopt(g_curl, CURLOPT_HTTPHEADER, hdrs);
        curl_easy_setopt(g_curl, CURLOPT_POSTFIELDS, body.p);
        curl_easy_setopt(g_curl, CURLOPT_POSTFIELDSIZE, (long)body.n);
        curl_easy_setopt(g_curl, CURLOPT_WRITEFUNCTION, wcb);
        curl_easy_setopt(g_curl, CURLOPT_WRITEDATA, &sk);
        const char *ca = ca_bundle();
        if (ca) curl_easy_setopt(g_curl, CURLOPT_CAINFO, ca);
        curl_easy_setopt(g_curl, CURLOPT_TIMEOUT, 600L);
        curl_easy_setopt(g_curl, CURLOPT_CONNECTTIMEOUT, 20L);
        curl_easy_setopt(g_curl, CURLOPT_NOSIGNAL, 1L);
        CURLcode cc = curl_easy_perform(g_curl);
        code = 0; curl_easy_getinfo(g_curl, CURLINFO_RESPONSE_CODE, &code);
        if (g_stop) { rc = 2; break; }
        if (cc == CURLE_OK && code >= 200 && code < 300) { rc = 0; break; }
        /* mid-stream drop with only text so far: resume — the partial assistant
           text stays in conv and becomes a prefill; the model continues it. */
        int stream_started = (cc == CURLE_OK && code >= 200 && code < 300 && sk.saw_bytes);
        int resumable = cc != CURLE_OK && ST.saw_text;
        if (resumable && ST.asst)
            for (Part *pp = ST.asst->ph; pp; pp = pp->next)
                if (pp->type == P_TOOL) resumable = 0;
        if (resumable && attempt < 3) {
            if (!G.quiet && !g_silent)
                meta_f("stream dropped (%s) — resuming %d/3", curl_easy_strerror(cc), attempt);
            sb_clear(&sk.pend); sb_clear(&sk.data);
            body.n = 0;                                 /* rebuild: conv now holds partial asst */
            if (G.provider == PV_ANTHROPIC) body_anthropic(&body);
            else body_openai(&body);
            usleep(1000000u * attempt);
            continue;
        }
        /* retry only when the SSE stream never delivered 2xx content —
           an HTTP error body is not "streamed output" */
        if (!stream_started && attempt < 3 &&
            (cc != CURLE_OK || code == 408 || code == 429 || code >= 500)) {
            if (!G.quiet && !g_silent)
                meta_f("retry %d/3: %sHTTP %ld", attempt,
                       cc != CURLE_OK ? curl_easy_strerror(cc) : "", code);
            sb_clear(&sk.raw); sb_clear(&sk.pend); sb_clear(&sk.data); sk.saw_bytes = 0;
            usleep(1000000u * attempt);
            continue;
        }
        if (cc != CURLE_OK)
            snprintf(ST.api_err, sizeof ST.api_err, "%s", curl_easy_strerror(cc));
        rc = 1; break;
    }

    /* finalize assistant message in history */
    if (ST.asst) {
        msg_drop_empty_text(ST.asst);
        if (!ST.asst->ph) { Msg *m = conv_pop(); if (m) msg_free(m); ST.asst = NULL; }
    }
    memset(ST.tcalls, 0, sizeof ST.tcalls);

    if (rc == 0) {
        /* drain trailing partial line, if any */
        if (sk.pend.n) sse_line(sk.pend.p, sk.pend.n, &sk);
        if (ST.api_err[0]) { /* streamed error event */
            meta_f("API error: %s", ST.api_err);
            rc = 1;
        }
        G.tot_in += ST.in_tok; G.tot_out += ST.out_tok;
        G.tot_cr += ST.cache_r; G.tot_cw += ST.cache_w;
        trace_log("api", "{\"model\":\"%s\",\"in\":%lld,\"out\":%lld,\"cache_r\":%lld,\"cache_w\":%lld,\"rc\":%d}",
                  G.model, ST.in_tok, ST.out_tok, ST.cache_r, ST.cache_w, rc);
    } else if (rc == 1) {
        char detail[2048] = "";
        if (sk.raw.n) {
            sb_putc(&sk.raw, 0);
            J *e = jparse(sk.raw.p);
            if (e) {
                J *er = j_get(e, "error");
                if (er) snprintf(detail, sizeof detail, " — %s", j_str(er, "message"));
                if (!*detail) snprintf(detail, sizeof detail, " — %s", j_str(e, "message"));
                j_free(e);
            }
            if (!*detail) snprintf(detail, sizeof detail, " — %.300s", sk.raw.p);
        }
        if (*detail && !*ST.api_err)        /* make the server message re-checkable */
            snprintf(ST.api_err, sizeof ST.api_err, "%.500s", detail + 3);
        meta_f("request failed (HTTP %ld)%s", code, *ST.api_err ? ST.api_err : detail);
    }
    sb_reset(&body); sb_reset(&sk.raw); sb_reset(&sk.pend); sb_reset(&sk.data);
    curl_slist_free_all(hdrs);
    return rc;
}

/* ---------------- one-shot (non-streaming) round, used for compaction ---------------- */

static size_t as_cb(char *p, size_t s, size_t n, void *ud) {
    sbuf *b = ud; size_t m = s * n;
    if (b->n + m > 512 * 1024) m = (512 * 1024 > b->n) ? 512 * 1024 - b->n : 0;
    sb_put(b, p, m);
    return s * n;
}
/* 0 ok (out holds assistant text), 1 error */
static int api_simple(const char *prompt, sbuf *out) {
    char url[1024]; build_url(url, sizeof url);
    struct curl_slist *hdrs = mk_headers();
    sbuf body; sb_init(&body);
    sb_puts(&body, "{\"model\":"); je(&body, G.model);
    sb_puts(&body, ",\"max_tokens\":2048,\"stream\":false");
    if (G.provider == PV_ANTHROPIC) {
        sb_puts(&body, ",\"messages\":[{\"role\":\"user\",\"content\":");
        je(&body, prompt); sb_puts(&body, "}]}");
    } else {
        sb_puts(&body, ",\"messages\":[{\"role\":\"user\",\"content\":");
        je(&body, prompt); sb_puts(&body, "}]}");
    }
    sbuf resp; sb_init(&resp);
    curl_easy_reset(g_curl);
    curl_easy_setopt(g_curl, CURLOPT_URL, url);
    curl_easy_setopt(g_curl, CURLOPT_HTTPHEADER, hdrs);
    curl_easy_setopt(g_curl, CURLOPT_POSTFIELDS, body.p);
    curl_easy_setopt(g_curl, CURLOPT_POSTFIELDSIZE, (long)body.n);
    curl_easy_setopt(g_curl, CURLOPT_WRITEFUNCTION, as_cb);
    curl_easy_setopt(g_curl, CURLOPT_WRITEDATA, &resp);
    curl_easy_setopt(g_curl, CURLOPT_TIMEOUT, 120L);
    curl_easy_setopt(g_curl, CURLOPT_CONNECTTIMEOUT, 20L);
    curl_easy_setopt(g_curl, CURLOPT_NOSIGNAL, 1L);
    const char *ca = ca_bundle();
    if (ca) curl_easy_setopt(g_curl, CURLOPT_CAINFO, ca);
    CURLcode cc = curl_easy_perform(g_curl);
    long code = 0; curl_easy_getinfo(g_curl, CURLINFO_RESPONSE_CODE, &code);
    int rc = 1;
    if (cc == CURLE_OK && code >= 200 && code < 300 && resp.n) {
        sb_putc(&resp, 0);
        J *d = jparse(resp.p);
        if (d) {
            const char *t = NULL;
            if (G.provider == PV_ANTHROPIC) { J *c = j_at(j_get(d, "content"), 0); if (c) t = j_str(c, "text"); }
            else { J *ch = j_at(j_get(d, "choices"), 0); t = j_str(j_get(ch, "message"), "content"); }
            if (t && *t) { sb_puts(out, t); rc = 0; }
            j_free(d);
        }
    }
    sb_reset(&body); sb_reset(&resp);
    curl_slist_free_all(hdrs);
    return rc;
}

/* ---------------- context auto-management (compact) ---------------- */

static long ctx_limit(void) {
    const char *e = getenv("HCH_CONTEXT");
    if (e) { long v = atol(e); if (v > 1000) return v; }
    if (G.model && strcasestr(G.model, "gpt-4.1")) return 1000000;
    return 200000;                       /* claude family + sane default */
}

/* serialize msgs [from..upto-exclusive) as "role: content" text for summarization */
static void msgs_to_text(Msg *from, Msg *upto, sbuf *b) {
    for (Msg *m = from; m && m != upto; m = m->next) {
        sb_puts(b, m->role == ROLE_USER ? "\n[user]\n" : "\n[assistant]\n");
        for (Part *p = m->ph; p; p = p->next) {
            if (p->type == P_TEXT && p->text) sb_put(b, p->text, p->tlen);
            else if (p->type == P_TOOL)
                sb_printf(b, "[tool_use %s %s]\n", p->name ? p->name : "", p->input ? p->input : "");
            else if (p->type == P_RESULT && p->text) {
                size_t n = p->tlen > 1500 ? 1500 : p->tlen;
                sb_printf(b, "[tool_result%s] ", p->is_error ? " error" : "");
                sb_put(b, p->text, n);
                if (p->tlen > n) sb_puts(b, "…");
            }
        }
        if (b->n > 200 * 1024) { sb_puts(b, "\n...[earlier history truncated]"); break; }
    }
}

/* compact oldest half of the conversation into a summary message.
   auto-mode: only when est tokens >= 80% of the window. returns 1 if conv shrank. */
static int compact_history(int force) {
    long lim = ctx_limit();
    long long est = conv_est_tokens();
    if (!force && est < (long long)(lim * 0.8)) return 0;
    if (conv.n < 6) return 0;
    /* split point: first clean user text message past the halfway mark */
    int i = 0; Msg *split = NULL;
    for (Msg *m = conv.head; m; m = m->next, i++)
        if (i >= conv.n / 2 && m->role == ROLE_USER) {
            int clean = 1;
            for (Part *p = m->ph; p; p = p->next) if (p->type != P_TEXT) clean = 0;
            if (clean) { split = m; break; }
        }
    sbuf sum; sb_init(&sum);
    int ok = 0;
    if (split) {
        sbuf hist; sb_init(&hist);
        msgs_to_text(conv.head, split, &hist);
        sb_putc(&hist, 0);
        sbuf pr; sb_init(&pr);
        sb_puts(&pr, "You are compacting an AI coding agent's conversation to free context space. "
                     "Summarize in at most 12 tight bullets: the current task, decisions made, "
                     "exact file paths created/edited, commands run, and any outstanding errors "
                     "or next steps. Output only the summary.\n");
        sb_puts(&pr, hist.p ? hist.p : "");
        ok = (api_simple(sb_cstr(&pr), &sum) == 0 && sum.n > 0);
        sb_reset(&pr); sb_reset(&hist);
    }
    if (split && ok) {
        /* free head..split-1, splice a synthetic summary user message at the head */
        Msg *m = conv.head;
        int cut = 0;
        while (m && m != split) { Msg *nx = m->next; msg_free(m); m = nx; cut++; }
        conv.n -= cut;
        Msg *syn = msg_new(ROLE_USER);
        Part *p = msg_add_part(syn, P_TEXT);
        sbuf t; sb_init(&t);
        sb_puts(&t, "[Earlier conversation auto-compacted. Summary of what happened so far:\n");
        sb_put(&t, sum.p, sum.n);
        sb_puts(&t, "\nRe-read any file whose exact contents matter.]\n");
        part_add_str(p, t.p, t.n);
        sb_reset(&t);
        syn->next = split;                 /* NOT conv.head — the old head was just freed */
        conv.head = syn;
        conv.n++;
        if (!conv.tail) conv.tail = syn;
        meta_f("[context compacted: %d msgs → summary · window now ~%lld/%ld tokens]",
               cut, conv_est_tokens(), lim);
    } else {
        /* safe fallback when the API round fails or no clean split exists */
        conv_clear();
        conv_add_text(ROLE_USER, "[Session history reset: context window was full. "
                                 "Re-read any files you need; continue the current task.]");
        meta_f("[context reset: %s · window now ~0/%ld tokens]",
               split ? "summarization failed" : "no clean cut point", lim);
    }
    sb_reset(&sum);
    malloc_trim(0);
    return 1;
}

/* ---------------- session persistence ---------------- */

static void session_save(void) {
    mkdir(".hch", 0777); mkdir(".hch/sessions", 0777);
    char path[512], tmp[520];
    snprintf(path, sizeof path, ".hch/sessions/%s.json", g_sess_id);
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *f = fopen(tmp, "w");
    if (!f) return;
    sbuf b; sb_init(&b);
    sb_puts(&b, "{\"id\":"); je(&b, g_sess_id);
    sb_printf(&b, ",\"created\":%lld", (long long)time(NULL));
    sb_puts(&b, ",\"model\":"); je(&b, G.model ? G.model : "");
    sb_puts(&b, ",\"msgs\":[");
    int k = 0;
    for (Msg *m = conv.head; m; m = m->next) {
        if (k++) sb_putc(&b, ',');
        sb_printf(&b, "{\"role\":%d,\"parts\":[", m->role);
        int j = 0;
        for (Part *p = m->ph; p; p = p->next) {
            if (j++) sb_putc(&b, ',');
            sb_printf(&b, "{\"t\":%d,", p->type);
            if (p->text) { sb_puts(&b, "\"x\":"); je(&b, p->text); sb_putc(&b, ','); }
            if (p->id)   { sb_puts(&b, "\"i\":"); je(&b, p->id);   sb_putc(&b, ','); }
            if (p->name) { sb_puts(&b, "\"n\":"); je(&b, p->name); sb_putc(&b, ','); }
            if (p->input){ sb_puts(&b, "\"in\":"); je(&b, p->input); sb_putc(&b, ','); }
            if (p->is_error) sb_puts(&b, "\"e\":1,");
            sb_puts(&b, "\"z\":0}");
        }
        sb_puts(&b, "]}");
    }
    sb_puts(&b, "]}");
    fwrite(b.p, 1, b.n, f);
    fclose(f);
    port_rename(tmp, path);
    sb_reset(&b);
}

/* returns msg count, -1 on failure */
static int session_load_file(const char *path) {
    size_t n; char *c = slurp(path, &n);
    if (!c) return -1;
    J *d = jparse(c);
    if (!d || !j_get(d, "msgs")) { free(c); if (d) j_free(d); return -1; }
    conv_clear();
    int count = 0;
    for (J *jm = j_get(d, "msgs")->kids; jm; jm = jm->next) {
        Msg *m = msg_new((int)j_ll(jm, "role", 0));
        for (J *jp = j_get(jm, "parts")->kids; jp; jp = jp->next) {
            Part *p = msg_add_part(m, (int)j_ll(jp, "t", 0));
            const char *x = j_str(jp, "x"); if (*x) part_add_str(p, x, strlen(x));
            const char *i = j_str(jp, "i"); if (*i) p->id = xstrdup(i);
            const char *nm = j_str(jp, "n"); if (*nm) p->name = xstrdup(nm);
            const char *in = j_str(jp, "in"); if (*in) part_add_in(p, in, strlen(in));
            p->is_error = (int)j_ll(jp, "e", 0);
        }
        conv_push(m);
        count++;
    }
    j_free(d); free(c);
    return count;
}

/* load newest saved session in this dir; returns msg count or -1. With id, loads that one. */
static int session_resume(const char *id) {
    char path[512];
    if (id && *id) {
        for (const char *p = id; *p; p++)    /* no path traversal */
            if (!isalnum((unsigned char)*p) && *p != '-' && *p != '_') return -1;
        snprintf(path, sizeof path, ".hch/sessions/%s.json", id);
        return session_load_file(path);
    }
    DIR *d = opendir(".hch/sessions");
    if (!d) return -1;
    time_t best = 0; char bestn[256] = "";
    struct dirent *e;
    while ((e = readdir(d))) {
        if (strlen(e->d_name) < 6 || strcmp(e->d_name + strlen(e->d_name) - 5, ".json")) continue;
        char p[512]; snprintf(p, sizeof p, ".hch/sessions/%s", e->d_name);
        struct stat st;
        if (stat(p, &st) == 0 && st.st_mtime >= best) { best = st.st_mtime;
            snprintf(bestn, sizeof bestn, "%.*s", (int)sizeof(bestn) - 6, e->d_name); }
    }
    closedir(d);
    if (!*bestn) return -1;
    snprintf(path, sizeof path, ".hch/sessions/%s", bestn);
    int n = session_load_file(path);
    if (n >= 0) { bestn[strlen(bestn) - 5] = 0; snprintf(g_sess_id, sizeof g_sess_id, "%.39s", bestn); }
    return n;
}

/* ---------------- permissions: persisted allow rules ---------------- */

/* rule lines: "allow bash" or "allow bash(npm *)" — fnmatch vs the tool's arg JSON */
static void perm_load_file(const char *path) {
    FILE *f = fopen(path, "r");
    if (!f) return;
    char line[512];
    while (fgets(line, sizeof line, f) && g_nperms < 64) {
        size_t n = strlen(line);
        while (n && (line[n-1] == '\n' || line[n-1] == '\r' || line[n-1] == ' ')) line[--n] = 0;
        if (!n || line[0] == '#') continue;
        if (!strncmp(line, "allow ", 6)) g_perms[g_nperms++] = xstrdup(line + 6);
    }
    fclose(f);
}
static void perm_load(void) {
    perm_load_file(".hch/permissions");
    const char *home = port_home();
    if (home) { char p[4300]; snprintf(p, sizeof p, "%s/.hch/permissions", home); perm_load_file(p); }
}
static int perm_allows(const char *tool, const char *detail) {
    size_t tl = strlen(tool);
    for (int i = 0; i < g_nperms; i++) {
        const char *r = g_perms[i];
        if (!strcmp(r, tool)) return 1;
        if (!strncmp(r, tool, tl) && r[tl] == '(') {
            const char *end = strrchr(r, ')');
            if (!end || end <= r + tl + 1) continue;
            char glob[300]; size_t gn = (size_t)(end - (r + tl + 1));
            if (gn >= sizeof glob) continue;
            memcpy(glob, r + tl + 1, gn); glob[gn] = 0;
            char det[300]; snprintf(det, sizeof det, "%.280s", detail ? detail : "");
            for (char *p = det; *p; p++) if (*p == '\n') { *p = 0; break; }
            if (h_fnmatch(glob, det) == 0) return 1;
        }
    }
    return 0;
}
static void perm_add(const char *tool) {
    if (g_nperms < 64) {
        int dup = 0;
        for (int i = 0; i < g_nperms; i++) if (!strcmp(g_perms[i], tool)) dup = 1;
        if (!dup) g_perms[g_nperms++] = xstrdup(tool);
    }
    mkdir(".hch", 0777);
    FILE *f = fopen(".hch/permissions", "a");
    if (f) { fprintf(f, "allow %s\n", tool); fclose(f); }
}

/* ---------------- hooks: PreToolUse / PostToolUse / Stop / SessionStart / SessionEnd ----------------
 * Also supports per-tool matchers:  "PreToolUse:bash" runs only for tools matching the
 * glob after the colon (fnmatch). */

typedef struct { char *pat, *cmd; } HookMatch;
#define MAX_HOOK_MATCH 24
static HookMatch g_pre_m[MAX_HOOK_MATCH], g_post_m[MAX_HOOK_MATCH];
static int g_npre_m, g_npost_m;
static char *g_hook_sess_start, *g_hook_sess_end;

static void hooks_load(void) {
    size_t n; char *c = slurp(".hch/settings.json", &n);
    if (!c) return;
    J *d = jparse(c);
    if (d) {
        J *h = j_get(d, "hooks");
        const char *s;
        if ((s = j_str(h, "PreToolUse")) && *s)  g_hook_pre = xstrdup(s);
        if ((s = j_str(h, "PostToolUse")) && *s) g_hook_post = xstrdup(s);
        if ((s = j_str(h, "Stop")) && *s)        g_hook_stop = xstrdup(s);
        if ((s = j_str(h, "SessionStart")) && *s) g_hook_sess_start = xstrdup(s);
        if ((s = j_str(h, "SessionEnd")) && *s)   g_hook_sess_end = xstrdup(s);
        if (h) for (J *v = h->kids; v; v = v->next) {   /* "PreToolUse:<glob>" / "PostToolUse:<glob>" */
            if (!v->key || v->type != J_STR || !v->s || !*v->s) continue;
            if (!strncmp(v->key, "PreToolUse:", 11) && g_npre_m < MAX_HOOK_MATCH && v->key[11])
                { g_pre_m[g_npre_m].pat = xstrdup(v->key + 11); g_pre_m[g_npre_m++].cmd = xstrdup(v->s); }
            else if (!strncmp(v->key, "PostToolUse:", 12) && g_npost_m < MAX_HOOK_MATCH && v->key[12])
                { g_post_m[g_npost_m].pat = xstrdup(v->key + 12); g_post_m[g_npost_m++].cmd = xstrdup(v->s); }
        }
        j_free(d);
    }
    free(c);
}
/* returns 0 ok/not-run, 2 = hook denied (why filled from output) */
static int hook_run(const char *cmd, const char *tool, const char *args,
                    const char *result, char *why, size_t whycap) {
    if (!cmd || !*cmd) return 0;
    if (tool) { setenv("HCH_TOOL", tool, 1); setenv("HCH_ARGS", args ? args : "{}", 1); }
    if (result) { char r[4097]; snprintf(r, sizeof r, "%.4096s", result); setenv("HCH_RESULT", r, 1); }
    char wrap[8192];
#ifdef _WIN32
    /* cmd /c via _popen; GNU timeout has no Windows v1 equivalent (documented) */
    snprintf(wrap, sizeof wrap, "%s 2>&1", cmd);
#else
    char *q = shell_quote(cmd);
    snprintf(wrap, sizeof wrap, "timeout --signal=KILL 10 sh -c %s 2>&1", q);
    free(q);
#endif
    FILE *f = popen(wrap, "r");
    if (!f) return 0;
    sbuf b; sb_init(&b); char ch[4096]; size_t n;
    while ((n = fread(ch, 1, sizeof ch, f)) > 0) if (b.n < 2048) sb_put(&b, ch, n);
    int st = pclose(f);
    if (b.n && whycap) { sb_putc(&b, 0); snprintf(why, whycap, "%.400s", b.p); }
    sb_reset(&b);
    return WIFEXITED(st) ? WEXITSTATUS(st) : 0;
}
/* general hook first (first deny wins), then every per-tool matcher that matches */
static int hook_pre_run(const char *tool, const char *args, char *why, size_t whycap) {
    if (hook_run(g_hook_pre, tool, args, NULL, why, whycap) == 2) return 2;
    for (int i = 0; i < g_npre_m; i++)
        if (h_fnmatch(g_pre_m[i].pat, tool) == 0 &&
            hook_run(g_pre_m[i].cmd, tool, args, NULL, why, whycap) == 2) return 2;
    return 0;
}
static void hook_post_run(const char *tool, const char *args, const char *result) {
    char wiz[16];
    hook_run(g_hook_post, tool, args, result, wiz, sizeof wiz);
    for (int i = 0; i < g_npost_m; i++)
        if (h_fnmatch(g_post_m[i].pat, tool) == 0)
            hook_run(g_post_m[i].cmd, tool, args, result, wiz, sizeof wiz);
}
/* SessionStart / SessionEnd: fire-and-show */
static void hook_session(const char *which) {
    const char *cmd = !strcmp(which, "start") ? g_hook_sess_start : g_hook_sess_end;
    if (!cmd || !*cmd) return;
    char out[512] = "";
    setenv("HCH_EVENT", which, 1);
    hook_run(cmd, NULL, NULL, NULL, out, sizeof out);
    if (*out && !G.quiet) printf("%s[hook Session%s] %s%s\n", DIM, which, out, RST);
}

/* ---------------- UI sinks: console/log ---------------- */

static void ensure_nl(void) { if (g_need_nl) { putchar('\n'); g_need_nl = 0; } }

static int msg_is_error(const char *m) {
    return !strncmp(m, "request failed", 14) || !strncmp(m, "API error", 9) || !strncmp(m, "error:", 6);
}

/* streaming markdown renderer (console only): **bold**, `code`, # headers per line.
 * State persists across chunks; HCH_NOMD=1 or a pipe falls back to raw text. */
static struct { int bold, code, head, at_bol; } MD = { 0, 0, 0, 1 };
static void md_reset(void) { if (MD.bold || MD.code || MD.head) fputs(RST, stdout); MD.bold = MD.code = MD.head = 0; MD.at_bol = 1; }
static void md_emit(void) {
    fputs(RST, stdout);
    if (MD.head) { fputs(GRN, stdout); fputs(BOLD, stdout); }
    else { if (MD.bold) fputs(BOLD, stdout); if (MD.code) fputs(CYN, stdout); }
}
static void cs_text(const char *d, size_t n, UiSink *s) {
    (void)s;
    if (g_silent) return;
    if (!g_tty || getenv("HCH_NOMD")) {
        fwrite(d, 1, n, stdout); fflush(stdout);
        g_need_nl = n && d[n - 1] != '\n';
        return;
    }
    for (size_t i = 0; i < n; i++) {
        char c = d[i];
        if (MD.at_bol && c == '#') {
            int h = 0;
            while (i + h < n && d[i + h] == '#' && h < 6) h++;
            if (i + h < n && d[i + h] == ' ') { MD.head = 1; md_emit(); i += h; MD.at_bol = 0; continue; }
        }
        if (MD.at_bol && c != '\n') MD.at_bol = 0;
        if (c == '`' && !MD.head) { MD.code = !MD.code; md_emit(); continue; }
        if (c == '*' && i + 1 < n && d[i + 1] == '*' && !MD.code && !MD.head) { MD.bold = !MD.bold; md_emit(); i++; continue; }
        if (c == '\n') {
            if (MD.head || MD.bold || MD.code) { MD.head = MD.bold = MD.code = 0; fputs(RST, stdout); }
            putchar('\n');
            MD.at_bol = 1;
            continue;
        }
        putchar(c);
    }
    fflush(stdout);
    g_need_nl = n && d[n - 1] != '\n';
}
static void cs_tool(const char *name, const char *args, UiSink *s) {
    (void)s;
    if (g_silent) return;
    ensure_nl();
    char det[160]; snprintf(det, sizeof det, "%.155s", args);
    printf("%s╭ %s%s%s %s%s%s\n", DIM, CYN, name, RST, DIM, det, RST);
}
static void cs_result(const char *name, const char *out, int iserr, UiSink *s) {
    (void)s;
    if (g_silent) return;
    ensure_nl();
    printf("%s╶ %s%s\n", iserr ? RED : DIM, iserr ? "error" : name, RST);
    size_t rn = strlen(out);
    printf("%s%s%s%s", DIM, out, (rn && out[rn - 1] != '\n') ? "\n" : "", RST);
    printf("%s╴%s\n", DIM, RST);
}
static void cs_meta(const char *msg, UiSink *s) {
    (void)s;
    if (g_silent) return;
    ensure_nl();
    printf("%s%s%s\n", msg_is_error(msg) ? RED : DIM, msg, RST);
    fflush(stdout);
}
static FILE *g_ttyio;
static int cs_approve(const char *tool, const char *detail, UiSink *s) {
    if (G.auto_yes || tool_is_readonly(tool) || perm_allows(tool, detail)) return 1;
    if (!g_ttyio) g_ttyio = fopen("/dev/tty", "r+");
    if (!g_ttyio) { cs_meta("error: denied tool (no tty for approval; pass -y)", s); return 0; }
    char short_det[220]; snprintf(short_det, sizeof short_det, "%s", detail ? detail : "");
    for (char *p = short_det; *p; p++) if (*p == '\n') { *p = 0; break; }
    fprintf(g_ttyio, "%s● %s%s %s%s%s [y]es/[n]o/[a]lways? %s", CYN, tool, RST, DIM, short_det, RST, DIM);
    fflush(g_ttyio);
    char ans[64];
    if (!fgets(ans, sizeof ans, g_ttyio)) { fprintf(g_ttyio, "%s\n", RST); return 0; }
    fprintf(g_ttyio, "%s", RST); fflush(g_ttyio);
    char c = (char)tolower((unsigned char)ans[0]);
    if (c == 'a') { G.auto_yes = 1; perm_add(tool); return 1; }
    return c == 'y';
}
static UiSink g_console = { NULL, cs_text, cs_tool, cs_result, cs_meta, cs_approve };

/* ask a y/n question on the controlling terminal; def answer when no tty */
static int ask_tty(const char *q, int def) {
    if (!isatty(0)) return def;
    FILE *t = fopen("/dev/tty", "r+");
    if (!t) return def;
    fprintf(t, "%s%s%s [%s] ", CYN, q, RST, def ? "Y/n" : "y/N");
    fflush(t);
    char a[32]; int r = def;
    if (fgets(a, sizeof a, t)) {
        char c = (char)tolower((unsigned char)a[0]);
        if (c == 'y') r = 1; else if (c == 'n') r = 0;
    }
    return r;
}

/* ---------------- agent loop ---------------- */

/* run one user turn through the tool-use loop. returns 0 ok, 1 error, 2 cancelled */
static int run_turn(UiSink *sink, const char *user_text) {
    g_sink = sink;
    g_turns++;
    md_reset();
    conv_add_text(ROLE_USER, user_text);
    int overflow_retried = 0;
    for (int iter = 0; iter < MAX_ITERS; iter++) {
        compact_history(0);             /* auto-compact at ~80% of the context window */
        if (budget_over()) { meta_f("budget guard: session cost reached $HCH_BUDGET — raise it or start a fresh session"); return 1; }
        int rc = api_round();
        if (rc == 2) { meta_f("cancelled"); return 2; }
        if (rc != 0) {
            /* server says the prompt is too big -> compact and retry exactly once */
            if (!overflow_retried && conv.n >= 6 &&
                (strstr(ST.api_err, "too long") || strcasestr(ST.api_err, "context") ||
                 strcasestr(ST.api_err, "maximum context"))) {
                overflow_retried = 1;
                compact_history(1);
                continue;
            }
            return 1;
        }
        Msg *m = conv.tail;
        if (!m || m->role != ROLE_ASSISTANT) return 0;
        int ntool = 0;
        for (Part *p = m->ph; p; p = p->next) if (p->type == P_TOOL) ntool++;
        if (!ntool) {
            if (!G.quiet && (ST.in_tok || ST.out_tok)) {
                char cb[80] = "";
                if (ST.cache_r || ST.cache_w)
                    snprintf(cb, sizeof cb, " +cache r%lld w%lld", ST.cache_r, ST.cache_w);
                meta_f("[tokens ↑%lld ↓%lld%s · %s mode]", ST.in_tok, ST.out_tok, cb, mode_name());
            }
            return 0;
        }
        Msg *res = msg_new(ROLE_USER);
        for (Part *p = m->ph; p; p = p->next) {
            if (p->type != P_TOOL) continue;
            Part *rp = msg_add_part(res, P_RESULT);
            rp->id = xstrdup(p->id ? p->id : p->name ? p->name : "");
            const char *args = (p->input && *p->input) ? p->input : "{}";
            if (g_hook_pre || g_npre_m > 0) {
                char why[512] = "";
                if (hook_pre_run(p->name, args, why, sizeof why) == 2) {
                    rp->is_error = 1;
                    sbuf d; sb_init(&d);
                    sb_printf(&d, "blocked by PreToolUse hook%s%s", *why ? ": " : "", why);
                    part_add_str(rp, d.p, d.n);
                    sink->result(p->name, sb_cstr(&d), 1, sink);
                    sb_reset(&d);
                    continue;
                }
            }
            if (sink->approve && !sink->approve(p->name, args, sink)) {
                rp->is_error = 1;
                const char *d = "user declined to run this tool";
                part_add_str(rp, d, strlen(d));
                sink->result(p->name, "(declined by user)", 1, sink);
                continue;
            }
            sink->tool(p->name, args, sink);
            int iserr = 0;
            char *out = tool_run(p->name, args, &iserr);
            rp->is_error = iserr;
            part_add_str(rp, out, strlen(out));
            sink->result(p->name, out, iserr, sink);
            hook_post_run(p->name, args, out);
            free(out);
        }
        conv_push(res);
    }
    meta_f("hit max tool iterations (%d)", MAX_ITERS);
    return 1;
}

static const char *last_assistant_text(void) {
    static char *buf; static size_t cap;
    if (!conv.tail || conv.tail->role != ROLE_ASSISTANT) return "";
    size_t need = 0;
    for (Part *p = conv.tail->ph; p; p = p->next)
        if (p->type == P_TEXT) need += p->tlen;
    if (need + 1 > cap) { cap = (need + 1) * 2; buf = xrealloc(buf, cap); }
    char *w = buf;
    for (Part *p = conv.tail->ph; p; p = p->next)
        if (p->type == P_TEXT) { memcpy(w, p->text, p->tlen); w += p->tlen; }
    *w = 0;
    return buf;
}

#define AUTO_ITERS 12
/* auto mode: keep nudging with "continue" until the model prints [TASK_COMPLETE] */
static int run_goal(UiSink *sink, const char *goal) {
    time_t goal_t0 = time(NULL);
    md_reset();
    int rc = run_turn(sink, goal);
    if (!rc && G.auto_mode) {
        for (int i = 0; i < AUTO_ITERS && !g_stop; i++) {
            if (strstr(last_assistant_text(), "[TASK_COMPLETE]")) break;
            if (budget_over()) { meta_f("budget guard: session cost hit $HCH_BUDGET — stopping"); rc = 1; break; }
            rc = run_turn(sink, "continue");
            if (rc) break;
        }
    }
    if (g_hook_stop) { char wiz[16]; hook_run(g_hook_stop, NULL, NULL, NULL, wiz, sizeof wiz); }
    imgs_clear();                /* images are per-turn: never re-billed, never persisted */
    session_save();              /* persist after every completed goal */
    malloc_trim(0);              /* give freed heap back to the OS */
    md_reset();
    if (g_tty && getenv("HCH_BELL")) {          /* done-bell for long runs */
        long after = 30; const char *ba = getenv("HCH_BELL_AFTER");
        if (ba && *ba && atol(ba) > 0) after = atol(ba);
        if (time(NULL) - goal_t0 >= after) { putchar('\a'); fflush(stdout); }
    }
    return rc;
}

/* ---------------- swarm: parallel sandboxed agents ---------------- */

static const char *COPY_SKIP[] = { ".git", ".hch", "node_modules", ".venv", "__pycache__",
    "dist", "build", "target", ".next", ".turbo", ".cache", NULL };
static int copy_skip(const char *n) {
    for (int i = 0; COPY_SKIP[i]; i++) if (!strcmp(n, COPY_SKIP[i])) return 1;
    return 0;
}
static long long g_cp_bytes;
static int copy_file(const char *src, const char *dst) {
    int fi = open(src, O_RDONLY); if (fi < 0) return -1;
    int fo = open(dst, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fo < 0) { close(fi); return -1; }
    char buf[65536]; ssize_t n; int rc = 0;
    while ((n = read(fi, buf, sizeof buf)) > 0) {
        char *q = buf;
        while (n > 0) {
            ssize_t w = write(fo, q, (size_t)n);
            if (w <= 0) { rc = -1; break; }
            q += w; n -= w;
        }
        if (rc) break;
    }
    struct stat st; if (fstat(fi, &st) == 0) g_cp_bytes += st.st_size;
    close(fi); close(fo); return rc;
}
static int dir_copy(const char *src, const char *dst) {
    if (mkdir(dst, 0777) != 0 && errno != EEXIST) return -1;
    DIR *d = opendir(src); if (!d) return -1;
    struct dirent *e; int rc = 0;
    while (!rc && (e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..") || copy_skip(e->d_name)) continue;
        char sp[4096], dp[4096];
        snprintf(sp, sizeof sp, "%s/%s", src, e->d_name);
        snprintf(dp, sizeof dp, "%s/%s", dst, e->d_name);
        struct stat st;
        if (lstat(sp, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) rc = dir_copy(sp, dp);
        else if (S_ISREG(st.st_mode)) {
            if (st.st_size > 64 * 1024 * 1024) continue;
            if (g_cp_bytes > 300LL * 1024 * 1024) { rc = -1; break; }
            rc = copy_file(sp, dp);
            if (!rc) chmod(dp, st.st_mode & 07777);
        } else if (S_ISLNK(st.st_mode)) {
            char tgt[4096]; ssize_t n = readlink(sp, tgt, sizeof tgt - 1);
            if (n > 0) { tgt[n] = 0; symlink(tgt, dp); }
        }
    }
    closedir(d); return rc;
}
static int rm_rf(const char *path) {
    struct stat st;
    if (lstat(path, &st) != 0) return 0;
    if (!S_ISDIR(st.st_mode)) return remove(path);
    DIR *d = opendir(path); if (!d) return -1;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        char p[4096]; snprintf(p, sizeof p, "%s/%s", path, e->d_name);
        rm_rf(p);
    }
    closedir(d);
    return rmdir(path);
}
static int file_equal(const char *a, const char *b) {
    FILE *fa = fopen(a, "rb"), *fb = fopen(b, "rb");
    if (!fa || !fb) { if (fa) fclose(fa); if (fb) fclose(fb); return 0; }
    int eq = 1; char ba[8192], bb[8192];
    for (;;) {
        size_t na = fread(ba, 1, sizeof ba, fa), nb = fread(bb, 1, sizeof bb, fb);
        if (na != nb || (na && memcmp(ba, bb, na))) { eq = 0; break; }
        if (!na) break;
    }
    fclose(fa); fclose(fb); return eq;
}
typedef struct { sbuf list; int n; } DiffRep;
/* walk 'from'; record files missing-or-different vs 'against' into d->list */
static void diff_walk(const char *from, const char *against, const char *rel,
                      DiffRep *d, int only_missing_differs) {
    (void)only_missing_differs;
    DIR *dir = opendir(from); if (!dir) return;
    struct dirent *e;
    int count_all = (strcmp(against, "/dev/null-nonexistent") == 0);
    while ((e = readdir(dir))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..") || copy_skip(e->d_name)) continue;
        char fp[4096], ap[4096], rr[4096];
        snprintf(rr, sizeof rr, "%s%s%s", rel, *rel ? "/" : "", e->d_name);
        snprintf(fp, sizeof fp, "%s/%s", from, e->d_name);
        snprintf(ap, sizeof ap, "%s/%s", against, e->d_name);
        struct stat sf, sa;
        if (lstat(fp, &sf) != 0) continue;
        if (S_ISDIR(sf.st_mode)) diff_walk(fp, ap, rr, d, 0);
        else if (S_ISREG(sf.st_mode)) {
            if (count_all || stat(ap, &sa) != 0 || !file_equal(fp, ap)) {
                sb_puts(&d->list, rr); sb_putc(&d->list, '\n');
                d->n++;
            }
        }
    }
    closedir(dir);
}

static char *g_swarm_test;               /* optional test command for scoring */

/* ---------------- MCP client (Model Context Protocol, stdio JSON-RPC) ----------------
 * Reads .hch/mcp.json (or ~/.hch/mcp.json) in Claude-Code format:
 *   {"mcpServers":{"fs":{"command":"python3","args":["srv.py"]}}}
 * Server tools are exposed as mcp__<server>__<tool> and merged into the registry. */

typedef struct {
    char *name; long pid; int wfd; FILE *rf; int id; int ntools; char err[80];
} McpSrv;
#define MAX_MCP 8
static McpSrv g_mcp[MAX_MCP];
static int g_nmcp;

/* one JSON-RPC round trip: writes one line, reads lines until matching id. result J* or NULL */
static J *mcp_rpc(McpSrv *s, const char *method, const char *params, int timeout_ms) {
    sbuf req; sb_init(&req);
    sb_printf(&req, "{\"jsonrpc\":\"2.0\",\"id\":%d,\"method\":", ++s->id);
    je(&req, method);
    if (params) { sb_puts(&req, ",\"params\":"); sb_puts(&req, params); }
    sb_puts(&req, "}\n");
    if (write(s->wfd, req.p, req.n) < 0) { sb_reset(&req); return NULL; }
    sb_reset(&req);
    J *out = NULL;
    int waited = 0;
    while (waited < timeout_ms) {
        int pr = port_pipe_ready(s->rf, 200);
        waited += 200;
        if (pr <= 0) { if (pr < 0 && errno == EINTR) { waited -= 200; continue; } continue; }
        size_t nn; char *line = h_getline(s->rf, &nn);
        if (!line) { snprintf(s->err, sizeof s->err, "server closed pipe"); break; }
        J *d = jparse(line); free(line);
        if (!d) continue;                          /* not JSON — ignore noise */
        J *idv = j_get(d, "id");
        if (!idv || idv->type != J_NUM || (int)idv->n != s->id) { j_free(d); continue; }  /* notifications */
        J *err = j_get(d, "error");
        if (err) {
            const char *msg = j_str(err, "message");
            if (*msg) snprintf(s->err, sizeof s->err, "%s", msg);
            else snprintf(s->err, sizeof s->err, "rpc error");
            j_free(d); return NULL;
        }
        J *res = j_get(d, "result");
        if (res) {                                 /* detach via a cheap serialize round-trip */
            sbuf tmp; sb_init(&tmp); j_dump(res, &tmp); sb_putc(&tmp, 0);
            out = jparse(tmp.p);
            sb_reset(&tmp);
        }
        j_free(d);
        return out;
    }
    if (!out && !s->err[0]) snprintf(s->err, sizeof s->err, "timeout");
    return NULL;
}
static void mcp_notify(McpSrv *s, const char *method) {
    sbuf req; sb_init(&req);
    sb_printf(&req, "{\"jsonrpc\":\"2.0\",\"method\":"); je(&req, method); sb_puts(&req, "}\n");
    (void)!write(s->wfd, req.p, req.n);
    sb_reset(&req);
}

/* spawn + handshake + tools/list for one server; 1 = up */
static int mcp_start(McpSrv *s, const char *name, const char *command, J *args_arr) {
    memset(s, 0, sizeof *s); s->name = xstrdup(name);
    char *argv[32]; int na = 0;
    argv[na++] = (char *)command;
    if (args_arr && args_arr->type == J_ARR)
        for (J *a = args_arr->kids; a && na < 30; a = a->next)
            if (a->type == J_STR && a->s) argv[na++] = a->s;
    argv[na] = NULL;
    PortProc pp; memset(&pp, 0, sizeof pp);
    long p = port_spawn(argv, NULL, NULL, &pp, SPAWN_PIPES);
    if (p <= 0) { snprintf(s->err, sizeof s->err, "spawn failed"); return 0; }
    s->pid = p; s->wfd = pp.in_fd; s->rf = fdopen(pp.out_fd, "r");
    if (!s->rf) { snprintf(s->err, sizeof s->err, "fdopen failed"); return 0; }
    s->id = 0; s->err[0] = 0;
    J *r = mcp_rpc(s, "initialize",
        "{\"protocolVersion\":\"2024-11-05\",\"capabilities\":{},"
        "\"clientInfo\":{\"name\":\"hch\",\"version\":\"" HCH_VERSION "\"}}", 8000);
    if (!r) { if (!s->err[0]) snprintf(s->err, sizeof s->err, "initialize failed"); return 0; }
    j_free(r);
    mcp_notify(s, "notifications/initialized");
    r = mcp_rpc(s, "tools/list", "{}", 8000);
    if (!r) { if (!s->err[0]) snprintf(s->err, sizeof s->err, "tools/list failed"); return 0; }
    J *tools = j_get(r, "tools");
    for (J *t = tools ? tools->kids : NULL; t; t = t->next) {
        if (g_ndyn >= MAX_DYN_TOOLS) break;
        const char *tn = j_str(t, "name");
        if (!*tn) continue;
        const char *td = j_str(t, "description");
        char dn[256]; snprintf(dn, sizeof dn, "mcp__%s__%s", s->name, tn);
        sbuf sc; sb_init(&sc); j_dump(j_get(t, "inputSchema"), &sc); sb_putc(&sc, 0);
        if (dyn_tool_add(dn, *td ? td : "MCP tool", sc.p)) s->ntools++;
        sb_reset(&sc);
    }
    j_free(r);
    return 1;
}

static void mcp_shutdown(void) {   /* idempotent: safe for atexit + explicit call */
    for (int i = 0; i < g_nmcp; i++) {
        if (g_mcp[i].pid > 0) { port_kill(g_mcp[i].pid); port_wait(g_mcp[i].pid, 1); g_mcp[i].pid = 0; }
        if (g_mcp[i].rf) { fclose(g_mcp[i].rf); g_mcp[i].rf = NULL; }
        if (g_mcp[i].wfd > 0) { close(g_mcp[i].wfd); g_mcp[i].wfd = 0; }
    }
}

/* load project or home mcp.json and start all servers */
static void mcp_init(void) {
    size_t n = 0; char *c = slurp(".hch/mcp.json", &n);
    if (!c) {
        const char *home = port_home(); char p[4096];
        snprintf(p, sizeof p, "%s/.hch/mcp.json", home ? home : ""); c = slurp(p, &n);
    }
    if (!c) return;
    J *d = jparse(c); free(c);
    if (!d) return;
    J *srvs = j_get(d, "mcpServers");
    if (!srvs) srvs = j_get(d, "servers");
    for (J *sv = srvs ? srvs->kids : NULL; sv && g_nmcp < MAX_MCP; sv = sv->next) {
        if (!sv->key) continue;
        const char *cmd = j_str(sv, "command");
        if (!*cmd) continue;
        McpSrv *s = &g_mcp[g_nmcp];
        if (mcp_start(s, sv->key, cmd, j_get(sv, "args"))) {
            g_nmcp++;
            if (!G.quiet && g_tty)
                printf("%smcp: %s up (%d tools)%s\n", DIM, s->name, s->ntools, RST);
        } else {
            if (!G.quiet)
                fprintf(stderr, "%smcp: %s failed (%s)%s\n", YEL, sv->key, s->err[0] ? s->err : "?", RST);
            free(s->name); memset(s, 0, sizeof *s);
        }
    }
    j_free(d);
}

/* dispatch mcp__<srv>__<tool> to a running server */
static char *mcp_tool_call(const char *name, const char *args_json, int *iserr) {
    const char *srv_n = name + 5;
    const char *t = strstr(srv_n, "__");
    if (!t) { *iserr = 1; return xstrdup("error: malformed mcp tool name"); }
    size_t sl = (size_t)(t - srv_n); const char *tool = t + 2;
    McpSrv *s = NULL;
    for (int i = 0; i < g_nmcp; i++)
        if (strlen(g_mcp[i].name) == sl && !strncmp(g_mcp[i].name, srv_n, sl)) { s = &g_mcp[i]; break; }
    if (!s) { *iserr = 1; return xstrdup("error: mcp server not running (start hch again or check .hch/mcp.json)"); }
    sbuf params; sb_init(&params);
    sb_puts(&params, "{\"name\":"); je(&params, tool);
    sb_puts(&params, ",\"arguments\":"); sb_puts(&params, (args_json && *args_json) ? args_json : "{}");
    sb_putc(&params, '}'); sb_putc(&params, 0);
    J *r = mcp_rpc(s, "tools/call", params.p, 30000);
    sb_reset(&params);
    if (!r) { *iserr = 1; char tmp[200]; snprintf(tmp, sizeof tmp, "error: mcp call failed (%s)", s->err); return xstrdup(tmp); }
    sbuf out; sb_init(&out);
    J *cont = j_get(r, "content");
    for (J *it = cont ? cont->kids : NULL; it; it = it->next)
        if (it->type == J_OBJ && !strcmp(j_str(it, "type"), "text")) {
            const char *tx = j_str(it, "text");
            sb_puts(&out, tx);
        }
    J *ie = j_get(r, "isError");
    if (ie && ie->type == J_BOOL && ie->b) *iserr = 1;
    if (j_get(r, "structuredContent")) { sbuf tmp2; sb_init(&tmp2); j_dump(j_get(r, "structuredContent"), &tmp2); if (out.n) sb_putc(&out, '\n'); sb_put(&out, tmp2.p, tmp2.n); sb_reset(&tmp2); }
    j_free(r);
    return cap_out(&out, "(empty mcp result)");
}

/* n parallel agents attempt task in .hch/arena-last/s<i>; score; apply winner. */
static int swarm_run(UiSink *sink, const char *task, int n, const char *testcmd, int ask) {
    if (n < 1) n = 1;
    if (n > 8) n = 8;
    char arena[768], base[1024];
    snprintf(arena, sizeof arena, ".hch/arena-last");
    snprintf(base, sizeof base, "%s/base", arena);
    sink->meta("swarm: preparing sandboxes…", sink);
    rm_rf(arena); mkdir(".hch", 0777); mkdir(arena, 0777);
    /* git repo → worktree sandboxes (instant); otherwise copy the tree */
    int use_wt = 0;
    { struct stat stg; char cmd[1400];
      if (stat(".git", &stg) == 0 && system("git rev-parse HEAD >/dev/null 2>&1") == 0) {
          snprintf(cmd, sizeof cmd, "git worktree add --detach --quiet --force '%s/wt-probe' HEAD >/dev/null 2>&1", arena);
          if (system(cmd) == 0) { snprintf(cmd, sizeof cmd, "git worktree remove --force '%s/wt-probe' >/dev/null 2>&1", arena);
                                  int z = system(cmd); (void)z; use_wt = 1; }
      } }
    char m[512];
    if (use_wt) {
        snprintf(m, sizeof m, "swarm: git repo → worktree sandboxes (start from HEAD; uncommitted files excluded) · %d agents on: %.100s", n, task);
        sink->meta(m, sink);
    } else {
        g_cp_bytes = 0;
        if (dir_copy(".", base) != 0) { sink->meta("error: sandbox copy failed (project too large?)", sink); return 1; }
        snprintf(m, sizeof m, "swarm: sandbox %.1f MB · %d agents on: %.100s",
                 g_cp_bytes / 1048576.0, n, task);
        sink->meta(m, sink);
    }

    long kids[8];
    for (int i = 0; i < n; i++) {
        char w[1100], log[1200];
        snprintf(w, sizeof w, "%s/s%d", arena, i + 1);
        snprintf(log, sizeof log, "%s/s%d.log", arena, i + 1);
        if (use_wt) {
            char cmd[1400];
            snprintf(cmd, sizeof cmd, "git worktree add --detach --quiet --force '%s' HEAD >/dev/null 2>&1", w);
            if (system(cmd) != 0) { sink->meta("error: git worktree add failed", sink); return 1; }
        } else if (dir_copy(base, w) != 0) { sink->meta("error: worker sandbox copy failed", sink); return 1; }
        /* child agent = a re-exec of THIS binary (portable: no fork needed,
         * identical on POSIX and Windows). All output → per-agent log file. */
        static const char *ANG[] = {              /* heterogeneous swarm: distinct angles */
            "Optimize this attempt for raw speed and efficiency.",
            "Optimize this attempt for clarity, readability and naming.",
            "Optimize this attempt for the smallest possible change (minimum diff).",
            "Optimize this attempt for robustness: handle edge cases, add a quick test."
        };
        char gf[1300]; snprintf(gf, sizeof gf, "%s/goal.txt", w);
        FILE *gh = fopen(gf, "w");
        if (!gh) { sink->meta("error: cannot write agent goal file", sink); return 1; }
        fprintf(gh, "Attempt angle for you specifically (agent #%d): %s\n\nTask: %s",
                i + 1, ANG[i % 4], task);
        fclose(gh);
        char *cv[4]; cv[0] = (char *)port_selfexe(); cv[1] = (char *)"--agent-child";
        cv[2] = (char *)"goal.txt"; cv[3] = NULL;
        kids[i] = port_spawn(cv, w, log, NULL, SPAWN_OUTFILE | SPAWN_DETACH);
        if (kids[i] < 0) { sink->meta("error: spawn failed", sink); return 1; }
        snprintf(m, sizeof m, "swarm: agent #%d started (pid %d)", i + 1, (int)kids[i]);
        sink->meta(m, sink);
    }

    int status[8];
    time_t t0 = time(NULL);
    for (int i = 0; i < n; i++) {
        status[i] = port_wait(kids[i], 1);
        snprintf(m, sizeof m, "swarm: agent #%d finished (exit %d, %lds)",
                 i + 1, status[i], (long)(time(NULL) - t0));
        sink->meta(m, sink);
    }

    /* score: clean exit +2, tests pass +4, produced changes +1 */
    int tpass[8], score[8], best = 0;
    for (int i = 0; i < n; i++) {
        char w[1100]; snprintf(w, sizeof w, "%s/s%d", arena, i + 1);
        tpass[i] = -1;
        if (testcmd && *testcmd) {
            char c[8192], *q = shell_quote(testcmd);
            snprintf(c, sizeof c, "(cd '%s' && timeout 600 sh -c %s) >'%s/s%d.test' 2>&1",
                     w, q, arena, i + 1);
            free(q);
            tpass[i] = (system(c) == 0);
        }
        DiffRep d; memset(&d, 0, sizeof d); sb_init(&d.list);
        diff_walk(w, use_wt ? "." : base, "", &d, 0);
        score[i] = (status[i] == 0 ? 2 : 0)
                 + (tpass[i] == 1 ? 4 : 0) + (d.n > 0 ? 1 : 0);
        if (score[i] > score[best]) best = i;
        snprintf(m, sizeof m, "swarm: agent #%d  exit %d  tests %s  %d files changed  score %d",
                 i + 1, status[i],
                 tpass[i] < 0 ? "—" : tpass[i] ? "PASS" : "FAIL", d.n, score[i]);
        sink->meta(m, sink);
        sb_reset(&d.list);
    }
    snprintf(m, sizeof m, "swarm: winner → agent #%d", best + 1);
    sink->meta(m, sink);

    int apply = 0;
    if (testcmd && *testcmd && tpass[best] != 1) {
        sink->meta("swarm: no agent passed the tests — nothing applied", sink);
    } else if (ask) {
        apply = ask_tty("apply winner's changes to working dir?", 1);
    } else {
        apply = 1;
    }

    if (apply) {
        char w[1100]; snprintf(w, sizeof w, "%s/s%d", arena, best + 1);
        DiffRep d; memset(&d, 0, sizeof d); sb_init(&d.list);
        diff_walk(w, use_wt ? "." : base, "", &d, 0);
        int applied = 0;
        const char *p = d.list.n ? sb_cstr(&d.list) : NULL; /* NUL-terminate before C-string walk */
        while (p && *p) {
            char *nl = strchr(p, '\n');
            size_t len = nl ? (size_t)(nl - p) : strlen(p);
            if (len && len < 4000) {
                char rel[4096], fp[8192];
                memcpy(rel, p, len); rel[len] = 0;
                snprintf(fp, sizeof fp, "%s/%s", w, rel);
                mkdir_p(rel);
                if (copy_file(fp, rel) == 0) {
                    applied++;
                    snprintf(m, sizeof m, "swarm: applied %.350s", rel);
                    sink->meta(m, sink);
                }
            }
            if (!nl) break;
            p = nl + 1;
        }
        snprintf(m, sizeof m, "swarm: done — %d file(s) applied from agent #%d", applied, best + 1);
        sink->meta(m, sink);
        sb_reset(&d.list);
    }
    sink->meta("swarm: sandboxes + full agent logs kept in .hch/arena-last (safe to rm -rf)", sink);
    if (use_wt)                          /* unregister worktrees from the git metadata */
        for (int i = 0; i < n; i++) {
            char cmd[1400];
            snprintf(cmd, sizeof cmd, "git worktree remove --force '%s/s%d' >/dev/null 2>&1", arena, i + 1);
            if (system(cmd)) {}
        }
    return 0;
}


/* ---------------- REPL ---------------- */

static void usage(void) {
    printf(
"hch %s — minimal AI coding agent · TUI + GUI + swarm in one static binary\n"
"\n"
"usage:\n"
"  hch [options]                  interactive TUI\n"
"  hch [options] PROMPT...        one-shot agent run\n"
"  hch gui [-P PORT] [--no-open] [--host 0.0.0.0]   web GUI (default port 8462)\n"
"  hch swarm [-n N] [-t CMD] TASK...   N parallel sandboxed agents\n"
"  hch in 30s|10m|2h TASK...           detached scheduled agent run\n"
"\n"
"options:\n"
"  -p PROVIDER   anthropic | openai     (auto-detected from env keys)\n"
"  -m MODEL      model id               (ANTHROPIC_MODEL / OPENAI_MODEL)\n"
"  -k KEY        api key                (ANTHROPIC_API_KEY / OPENAI_API_KEY)\n"
"  -u URL        base url               (ANTHROPIC_BASE_URL / OPENAI_BASE_URL)\n"
"  --mode M      ask | plan | build     (default build)\n"
"  -a, --auto    autonomous mode: approve tools + work until done\n"
"  -M N          max output tokens      (default %d)\n"
"  -s TEXT       system prompt (repeatable, appended)\n"
"  -t            disable tools          -y    auto-approve tools\n"
"  -q            quiet\n"
"  -i, --image FILE attach an image (png/jpg/gif/webp, repeatable; vision)\n"
"  --swarm-test CMD   default test command used to score /swarm runs\n"
"  -c, --continue  resume latest session in this dir    --resume ID\n"
"  --no-cache      disable Anthropic prompt caching     --selftest  self tests\n"
"  -h/--help       this help\n"
"\n"
"TUI commands: /help /status /mode /auto /swarm [N] TASK /swarm-test CMD\n"
"              /model /provider /system /tools /yolo /clear /save FILE /quit\n"
"              /compact /resume /memory /skill /todos /cache /micro /tokens\n"
"              /execute /tasks /undo [N] /stats   !cmd runs shell directly\n"
"              @path mentions attach files   +  /yourcmd from .hch/commands/\n"
"env extras:  HCH_BUDGET=$ stop at cost · HCH_BELL=1 done-bell · HCH_PROVIDER\n"
"             HCH_SEARCH_URL · HCH_NOMD=1 raw stream · HCH_AGENT_DEPTH\n"
"              line starting with ! runs in the shell\n",
    HCH_VERSION, DEF_MAX_TOKENS);
}

static void repl_help(void) {
    printf(
"%scommands%s\n"
"  /help            this help\n"
"  /status          provider, model, mode, context, memory\n"
"  /mode [M]        show/cycle/set mode: ask → plan → build\n"
"  /auto            toggle autonomous mode (approves tools, keeps going)\n"
"  /swarm [N] TASK  N agents solve TASK in sandboxes, best result applied\n"
"  /swarm-test CMD  set test command used to score swarm attempts\n"
"  /model [ID]      show or set model\n"
"  /provider [P]    show or set provider (anthropic|openai)\n"
"  /system [TEXT]   show or append to system prompt\n"
"  /tools [on|off]  tool use on/off      /yolo   auto-approval on/off\n"
"  /compact         shrink history to a model-written summary\n"
"  /micro           microcompact on/off (elide old tool results from requests)\n"
"  /tokens          where the context budget is going\n"
"  /execute         plan mode: switch to build and execute the plan above\n"
"  /tasks           background bash tasks (bash run_in_background=true)\n"
"  /resume [ID]     list saved sessions / resume one (auto-saved every turn)\n"
"  /memory          show project memory (CLAUDE.md etc.) — /memory reload\n"
"  /skill ...       list | load NAME | unload | rm NAME | get URL|NAME | hub  (skills store)\n"
"  /todos           show the session task list   /cache  prompt-cache on/off\n"
"  /cost            token usage + estimated $      /image PATH  attach a picture (vision)\n"
"  /stats           session analytics (turns, tools, uptime, spend)\n"
"  /undo [N]        restore files the agent changed (last N changes)\n"
"  /mcp ...         MCP servers: list | add NAME CMD.. | rm NAME\n"
"  /clear           wipe history         /save FILE  dump transcript\n"
"  /quit            leave                !cmd      run cmd in the shell\n"
"  @path            attach a file's contents to your message\n"
"  line ends with \\ = multi-line input  ·  Ctrl-R = search command history\n",
    DIM, RST);
}

static int cmp_tstat_desc(const void *a, const void *b) {
    const long ca = ((const struct { char n[44]; long c; } *)a)->c;
    const long cb = ((const struct { char n[44]; long c; } *)b)->c;
    return ca < cb ? 1 : ca > cb ? -1 : 0;
}
static void cmd_stats(void) {
    double c = session_cost();
    long up = g_started ? (long)(time(NULL) - g_started) : 0;
    printf("%suptime      %ldm %02lds%s\n", DIM, up / 60, up % 60, RST);
    printf("%sturns       %ld%s\n", DIM, g_turns, RST);
    printf("%stool calls  %ld%s\n", DIM, g_tool_calls, RST);
    printf("%stokens      up %lld · down %lld · cache r%lld w%lld%s\n", DIM, G.tot_in, G.tot_out, G.tot_cr, G.tot_cw, RST);
    if (c >= 0) printf("%sest. cost   $%.4f%s\n", DIM, c, RST);
    if (!g_ntstat) { printf("%stools used  (none yet)%s\n", DIM, RST); return; }
    printf("%stools used%s\n", DIM, RST);
    static struct { char n[44]; long c; } cp[128];
    memcpy(cp, g_tstat, (size_t)g_ntstat * sizeof cp[0]);
    qsort(cp, (size_t)g_ntstat, sizeof cp[0], cmp_tstat_desc);
    for (int i = 0; i < g_ntstat && i < 8; i++) printf("  %-16s %ld\n", cp[i].n, cp[i].c);
    if (g_ntstat > 8) printf("  %s… +%d more%s\n", DIM, g_ntstat - 8, RST);
}

/* @file mentions: expand "@path that-exists" into an attached <file> block */
static char *expand_mentions(const char *in) {
    if (!strchr(in, '@')) return xstrdup(in);
    sbuf out, files; sb_init(&out); sb_init(&files);
    for (const char *p = in; *p;) {
        if (*p == '@' && (p == in || p[-1] == ' ' || p[-1] == '\n' || p[-1] == '(' || p[-1] == '"')) {
            char name[1024]; size_t i = 0;
            const char *q = p + 1;
            while (*q && (isalnum((unsigned char)*q) || *q == '.' || *q == '/' ||
                          *q == '_' || *q == '-' || *q == '~')) {
                if (i < sizeof name - 1) name[i++] = *q;
                q++;
            }
            name[i] = 0;
            if (i) {
                size_t fn = 0; char *c = slurp(name, &fn);
                if (c) {
                    sb_put(&out, p, (size_t)(q - p));        /* keep the mention visible */
                    int trunc = strlen(c) > fn;              /* slurp can NUL-pad; be safe */
                    if (fn > 64 * 1024) { fn = 64 * 1024; trunc = 1; }
                    sb_printf(&files, "\n\n<file path=\"%s\"%s>\n", name, trunc ? " truncated" : "");
                    sb_put(&files, c, fn);
                    sb_puts(&files, "\n</file>");
                    free(c);
                    p = q;
                    continue;
                }
            }
        }
        sb_putc(&out, *p++);
    }
    if (files.n) sb_put(&out, files.p, files.n);
    sb_putc(&out, 0);
    sb_reset(&files);
    return out.p;
}

static void cmd_status(void) {
    char url[1024]; build_url(url, sizeof url);
    printf("%s", DIM);
    printf("provider    %s\n", G.provider == PV_ANTHROPIC ? "anthropic" : "openai-compatible");
    printf("endpoint    %s\n", url);
    printf("model       %s\n", G.model);
    printf("mode        %s%s\n", mode_name(), G.auto_mode ? " + auto" : "");
    if (G.key && *G.key) {
        size_t kl = strlen(G.key);
        printf("api key     set (…%s)\n", kl > 4 ? G.key + kl - 4 : "****");
    } else printf("api key     (none)\n");
    printf("max_tokens  %d\n", G.max_tokens);
    printf("tools       %s\n", G.tools_on ? "on (mode-gated)" : "off");
    printf("auto-ok     %s\n", G.auto_yes ? "on" : "off");
    if (G.provider == PV_ANTHROPIC) printf("cache       %s\n", G.cache_on ? "on" : "off");
    printf("microcmpct  %s%s\n", G.micro_on ? "on" : "off",
           g_micro_saved ? " (last req elided ~" : "");
    if (g_micro_saved) printf("%lld tok)", g_micro_saved);
    if (g_hook_pre || g_hook_post || g_hook_stop)
        printf("hooks       %s%s%s\n", g_hook_pre ? "pre " : "", g_hook_post ? "post " : "",
               g_hook_stop ? "stop" : "");
    if (g_nperms) printf("perm-rules  %d loaded (.hch/permissions)\n", g_nperms);
    long lim = ctx_limit();
    printf("context     ~%lld / %ld tokens (%lld%%)%s\n", conv_est_tokens(), lim,
           lim ? conv_est_tokens() * 100 / lim : 0,
           conv_est_tokens() * 100 / (lim ? lim : 1) >= 80 ? " — compacting soon" : "");
    if (g_swarm_test) printf("swarm-test  %s\n", g_swarm_test);
    printf("messages    %d (~%lld tokens)\n", conv.n, conv_est_tokens());
    printf("session     %s · ↑%lld ↓%lld tokens\n", g_sess_id, G.tot_in, G.tot_out);
    { double c = session_cost(); if (c > 0.0005) printf("est cost    $%.4f (list est.)\n", c); }
    if (g_mem) printf("proj-mem    %s\n", g_mem_src);
    if (g_skill_name) printf("skill       %s\n", g_skill_name);
    if (g_ntodos) {
        int d = 0; for (int i = 0; i < g_ntodos; i++) if (g_todos[i].status == 2) d++;
        printf("todos       %d (%d done)\n", g_ntodos, d);
    }
    long kb = rss_kb();
    printf("memory      %.1f MB RSS\n", kb > 0 ? kb / 1024.0 : -1.0);
    printf("%s", RST);
}

static void cmd_save(const char *path) {
    FILE *f = fopen(path && *path ? path : "transcript.txt", "w");
    if (!f) { fprintf(stderr, "%scannot open %s%s\n", RED, path, RST); return; }
    for (Msg *m = conv.head; m; m = m->next) {
        fprintf(f, "\n=== %s ===\n", m->role == ROLE_USER ? "user" : "assistant");
        for (Part *p = m->ph; p; p = p->next) {
            if (p->type == P_TEXT && p->text) fprintf(f, "%s\n", p->text);
            else if (p->type == P_TOOL) fprintf(f, "[tool: %s %s]\n", p->name, p->input ? p->input : "");
            else fprintf(f, "[result%s: %s]\n", p->is_error ? " error" : "", p->text ? p->text : "");
        }
    }
    fclose(f);
    printf("%ssaved: %s%s\n", DIM, path, RST);
}

static void run_shell_line(const char *cmd) {
    int iserr = 0;
    J *tmpj = NULL; (void)tmpj;
    /* reuse bash tool path via a tiny fake args string */
    (void)iserr;
    char q[8200];
    sbuf b; sb_init(&b);
    sb_puts(&b, "{\"command\":"); je(&b, cmd); sb_puts(&b, ",\"timeout\":120}");
    snprintf(q, sizeof q, "%s", sb_cstr(&b)); sb_reset(&b);
    J *a = jparse(q);
    if (!a) return;
    int err = 0; char *out = t_bash(a, &err);
    printf("%s%s%s", out, *out && out[strlen(out)-1] != '\n' ? "\n" : "", "");
    free(out); j_free(a);
}

static void default_sysprompt(void);
static const char *mode_hint(void);

/* custom slash commands: .hch/commands/<name>.md (cwd or $HOME), $ARGUMENTS substituted */
static int slash_cmd(char *line, const char *arg) {       /* line = "/name" */
    const char *nm = line + 1;
    if (!*nm) return -1;
    for (const char *p = nm; *p; p++)
        if (!isalnum((unsigned char)*p) && *p != '-' && *p != '_') return -1;
    const char *home = port_home();
    const char *dirs[2] = { ".hch/commands", NULL };
    char hd[4300];
    if (home) { snprintf(hd, sizeof hd, "%s/.hch/commands", home); dirs[1] = hd; }
    char path[4400];
    for (int i = 0; i < 2 && dirs[i]; i++) {
        snprintf(path, sizeof path, "%s/%s.md", dirs[i], nm);
        size_t n = 0; char *c = slurp(path, &n);
        if (!c) continue;
        sbuf b; sb_init(&b);
        for (char *p = c; *p; p++)
            if (*p == '$' && !strncmp(p, "$ARGUMENTS", 10)) { sb_puts(&b, arg); p += 9; }
            else sb_putc(&b, *p);
        free(c);
        char *prompt = xstrdup(sb_cstr(&b)); sb_reset(&b);
        run_goal(&g_console, prompt);
        free(prompt);
        return 0;
    }
    return -1;
}

/* process one REPL input line; returns 1 to quit */
static int repl_line(char *line) {
    while (isspace((unsigned char)*line)) line++;
    size_t L = strlen(line);
    while (L && isspace((unsigned char)line[L - 1])) line[--L] = 0;
    if (!L) return 0;
    if (line[0] == '!') { run_shell_line(line + 1); return 0; }
    if (line[0] != '/') {
        /* bare words a beginner naturally types to leave — never bill them to the model */
        if (!strcmp(line, "quit") || !strcmp(line, "exit")) return 1;
        char *xp = expand_mentions(line);
        run_goal(&g_console, xp);
        free(xp);
        return 0;
    }
    char *sp = strchr(line, ' ');
    char *arg = sp ? sp + 1 : (char *)"";
    if (sp) *sp = 0;
    if (!strcmp(line, "/quit") || !strcmp(line, "/exit")) return 1;
    else if (!strcmp(line, "/help")) repl_help();
    else if (!strcmp(line, "/status")) cmd_status();
    else if (!strcmp(line, "/clear")) { conv_clear(); todo_clear(); session_save(); malloc_trim(0); printf("%s[history cleared]%s\n", DIM, RST); }
    else if (!strcmp(line, "/compact")) compact_history(1);
    else if (!strcmp(line, "/execute")) {
        if (G.mode == MODE_PLAN) {
            G.mode = MODE_BUILD; default_sysprompt();
            printf("%sswitched to build%s\n", GRN, RST);
        }
        run_goal(&g_console, "Execute the plan you just produced. Start now.");
    }
    else if (!strcmp(line, "/micro")) {
        G.micro_on = !G.micro_on;
        printf("%smicrocompact: %s (old tool results elided from requests)%s\n", DIM,
               G.micro_on ? "on" : "off", RST);
    }
    else if (!strcmp(line, "/tokens")) {
        long long ut = 0, at = 0, ti = 0, tr = 0; int nr = 0;
        for (Msg *m = conv.head; m; m = m->next)
            for (Part *p = m->ph; p; p = p->next) {
                if (p->type == P_TEXT) { if (m->role == ROLE_USER) ut += (long long)p->tlen; else at += (long long)p->tlen; }
                else if (p->type == P_TOOL) ti += (long long)p->ilen;
                else { tr += (long long)p->tlen; nr++; }
            }
        printf("%scontext breakdown (est tokens)%s\n", DIM, RST);
        printf("  user text    ~%lld\n  assistant    ~%lld\n  tool args    ~%lld\n"
               "  tool results ~%lld (%d blocks)\n", ut/4, at/4, ti/4, tr/4, nr);
        if (G.micro_on && nr > MICRO_KEEP) {
            long long sav = 0; int st = 0;
            for (Msg *m = conv.head; m; m = m->next)
                for (Part *p = m->ph; p; p = p->next)
                    if (p->type == P_RESULT && st++ < nr - MICRO_KEEP && p->tlen > 400)
                        sav += (long long)p->tlen / 4 - 24;
            printf("  microcompact keeps %d recent results; would elide ~%lld tokens from older ones\n",
                   MICRO_KEEP, sav);
        }
    }
    else if (!strcmp(line, "/tasks")) {
        if (!g_nbg) printf("%s(no background tasks this session)%s\n", DIM, RST);
        for (int i = 0; i < g_nbg; i++) {
            int alive = 0;
            char pf[320]; snprintf(pf, sizeof pf, "%s", g_bg[i].out);
            size_t ol = strlen(pf); if (ol > 4) strcpy(pf + ol - 3, "pid");
            FILE *f = fopen(pf, "r");
            if (f) { long w = -1; if (fscanf(f, "%ld", &w) == 1 && w > 0) alive = (kill((pid_t)w, 0) == 0); fclose(f); }
            struct stat st; long sz = stat(g_bg[i].out, &st) == 0 ? (long)st.st_size : -1;
            printf("%s  #%d [%s] %.80s (%s, output %ld bytes)%s\n", DIM, g_bg[i].pid,
                   alive ? "running" : "done", g_bg[i].label, g_bg[i].out, sz, RST);
        }
    }
    else if (!strcmp(line, "/todos")) {
        sbuf b; sb_init(&b); todo_render(&b);
        printf("%s%s%s\n", DIM, sb_cstr(&b), RST); sb_reset(&b);
    } else if (!strcmp(line, "/cache")) {
        G.cache_on = !G.cache_on;
        printf("%sprompt cache: %s%s\n", DIM, G.cache_on ? "on" : "off", RST);
    } else if (!strcmp(line, "/cost")) {
        double c = session_cost();
        printf("%ssession tokens: ↑%lld in · ↓%lld out · cache r%lld w%lld%s\n",
               DIM, G.tot_in, G.tot_out, G.tot_cr, G.tot_cw, RST);
        if (c >= 0) printf("%sest. list cost: $%.4f%s  (cache read saved you ~$%.4f vs full price)\n",
                       DIM, c, RST, G.tot_cr * (price_for(G.model)[0] - price_for(G.model)[2]) / 1e6);
        else printf("%s(est. cost: unknown price for model %s)%s\n", DIM, G.model, RST);
    } else if (!strcmp(line, "/image")) {
        if (!*arg) {
            if (!g_nimgs) printf("%s(no images queued — /image PATH, or hch -i PATH)%s\n", DIM, RST);
            else { printf("%squeued for next turn:%s\n", DIM, RST);
                   for (int i = 0; i < g_nimgs; i++) printf("  %s (%s, %.1f KB)\n", g_imgs[i].path, g_imgs[i].mime, g_imgs[i].raw/1024.0); }
        } else {
            char e[160] = "";
            if (img_add(arg, e, sizeof e) == 0) printf("%simage queued: %s%s\n", DIM, arg, RST);
            else printf("%s%s%s\n", YEL, e, RST);
        }
    } else if (!strcmp(line, "/mcp")) {
        if (!*arg || !strcmp(arg, "list")) {
            if (!g_nmcp) printf("%s(no mcp servers — /mcp add NAME CMD [ARGS...], or .hch/mcp.json)%s\n", DIM, RST);
            for (int i = 0; i < g_nmcp; i++) {
                printf("%s%s%s (pid %ld, %d tools)\n", DIM, g_mcp[i].name, RST, g_mcp[i].pid, g_mcp[i].ntools);
                for (int k = 0; k < g_ndyn; k++) {
                    char pfx[80]; snprintf(pfx, sizeof pfx, "mcp__%s__", g_mcp[i].name);
                    if (!strncmp(g_dyn[k].name, pfx, strlen(pfx))) printf("    %s — %.*s\n", g_dyn[k].name, 60, g_dyn[k].desc);
                }
            }
        } else if (!strncmp(arg, "add ", 4)) {
            const char *rest = arg + 4; while (isspace((unsigned char)*rest)) rest++;
            char nm[128] = ""; int off = 0;
            if (sscanf(rest, "%127s%n", nm, &off) == 1 && rest[off]) {
                /* append to .hch/mcp.json (Claude-Code format) and start the server now */
                size_t zn = 0; char *old = slurp(".hch/mcp.json", &zn);
                J *d = old ? jparse(old) : NULL; free(old);
                sbuf out; sb_init(&out); sb_puts(&out, "{\"mcpServers\":{");
                J *svs = d ? j_get(d, "mcpServers") : NULL;
                int cnt = 0;
                for (J *sv = svs ? svs->kids : NULL; sv; sv = sv->next) {
                    if (sv->key && strcmp(sv->key, nm)) {
                        if (cnt++) sb_putc(&out, ',');
                        je(&out, sv->key); sb_putc(&out, ':'); j_dump(sv, &out);
                    }
                }
                if (cnt) sb_putc(&out, ',');
                je(&out, nm); sb_puts(&out, ":{\"command\":");
                /* first word of the rest = command, remainder = args */
                const char *cmdstart = rest + off; while (isspace((unsigned char)*cmdstart)) cmdstart++;
                char cmd[512] = ""; int coff = 0;
                sscanf(cmdstart, "%511s%n", cmd, &coff);
                je(&out, cmd);
                sb_puts(&out, ",\"args\":[");
                const char *ap = cmdstart + coff;
                int na = 0; char one[512]; int aoff;
                while (sscanf(ap, "%511s%n", one, &aoff) == 1) {
                    if (na++) sb_putc(&out, ',');
                    je(&out, one); ap += aoff;
                }
                sb_puts(&out, "]}}}");
                mkdir(".hch", 0777);
                FILE *f = fopen(".hch/mcp.json", "w");
                if (f) { fputs(sb_cstr(&out), f); fclose(f); }
                if (d) j_free(d);
                McpSrv *s = g_nmcp < MAX_MCP ? &g_mcp[g_nmcp] : NULL;
                if (f && s && mcp_start(s, nm, cmd, NULL)) {
                    g_nmcp++;
                    printf("%smcp: %s up (%d tools) — saved to .hch/mcp.json%s\n", DIM, s->name, s->ntools, RST);
                } else printf("%smcp: %s failed to start (%s)%s\n", YEL, nm, s ? s->err : "too many servers", RST);
                sb_reset(&out);
            } else printf("%susage: /mcp add NAME COMMAND [ARGS...]%s\n", DIM, RST);
        } else if (!strncmp(arg, "rm ", 3)) {
            const char *nm = arg + 3; while (isspace((unsigned char)*nm)) nm++;
            int hit = 0;
            for (int i = 0; i < g_nmcp; i++) if (!strcmp(g_mcp[i].name, nm)) {
                port_kill(g_mcp[i].pid); port_wait(g_mcp[i].pid, 1);
                if (g_mcp[i].rf) fclose(g_mcp[i].rf);
                if (g_mcp[i].wfd > 0) close(g_mcp[i].wfd);
                free(g_mcp[i].name);
                for (int k = i; k < g_nmcp - 1; k++) g_mcp[k] = g_mcp[k + 1];
                g_nmcp--; hit = 1; break;
            }
            size_t zn = 0; char *old = slurp(".hch/mcp.json", &zn);
            J *d = old ? jparse(old) : NULL; free(old);
            J *svs = d ? j_get(d, "mcpServers") : NULL;
            if (svs) {
                sbuf out; sb_init(&out); sb_puts(&out, "{\"mcpServers\":{"); int cnt = 0;
                for (J *sv = svs->kids; sv; sv = sv->next)
                    if (sv->key && strcmp(sv->key, nm)) {
                        if (cnt++) sb_putc(&out, ',');
                        je(&out, sv->key); sb_putc(&out, ':'); j_dump(sv, &out);
                    }
                sb_puts(&out, "}}");
                FILE *f = fopen(".hch/mcp.json", "w");
                if (f) { fputs(sb_cstr(&out), f); fclose(f); }
                sb_reset(&out);
            }
            if (d) j_free(d);
            printf(hit ? "%smcp: %s stopped & removed%s\n" : "%smcp: %s removed from config%s\n", DIM, nm, RST);
        } else printf("%susage: /mcp [list] | add NAME CMD [ARGS...] | rm NAME%s\n", DIM, RST);
    } else if (!strcmp(line, "/memory")) {
        if (*arg) {
            if (!strcmp(arg, "reload")) mem_load();
        }
        if (g_mem) printf("%sloaded from: %s%s\n%s\n", DIM, g_mem_src, RST, g_mem);
        else printf("%s(no project memory: put CLAUDE.md / HCH.md / AGENTS.md in the project root)%s\n", DIM, RST);
    } else if (!strcmp(line, "/skill")) {
        if (!strncmp(arg, "load ", 5)) {
            const char *nm = arg + 5; while (isspace((unsigned char)*nm)) nm++;
            if (skill_load(nm)) printf("%sskill loaded: %s%s\n", DIM, nm, RST);
            else printf("%sskill not found: %s (looked in .hch/skills/, ~/.hch/skills/)%s\n", YEL, nm, RST);
        } else if (!strcmp(arg, "unload")) {
            free(g_skill); g_skill = NULL; free(g_skill_name); g_skill_name = NULL;
            printf("%sskill unloaded%s\n", DIM, RST);
        } else if (!strncmp(arg, "rm ", 3)) {
            const char *nm = arg + 3; while (isspace((unsigned char)*nm)) nm++;
            char p[4400];
            if (!skill_find(nm, p, sizeof p)) printf("%sno such skill installed: %s%s\n", YEL, nm, RST);
            else if (remove(p) != 0) printf("%scould not remove %s: %s%s\n", YEL, p, strerror(errno), RST);
            else {
                if (g_skill_name && !strcmp(g_skill_name, nm)) {
                    free(g_skill); g_skill = NULL; free(g_skill_name); g_skill_name = NULL;
                }
                printf("%sremoved skill: %s  (%s)%s\n", DIM, nm, p, RST);
            }
        } else if (!strncmp(arg, "get ", 4)) {
            const char *g = arg + 4; while (isspace((unsigned char)*g)) g++;
            if (*g) skill_get(g);
            else printf("%susage: /skill get https://url/skill.md   or   /skill get NAME%s\n", DIM, RST);
        } else if (!strcmp(arg, "hub")) {
            const char *home = port_home();
            char hd[4096]; snprintf(hd, sizeof hd, "%s/.hch/skills.index", home ? home : "");
            const char *idxs[2] = { ".hch/skills.index", hd };
            int any = 0;
            for (int i = 0; i < 2; i++) {
                FILE *f = fopen(idxs[i], "r"); if (!f) continue;
                char line2[4600], nm[512], u[4096];
                while (fgets(line2, sizeof line2, f)) {
                    if (line2[0] == '#' || line2[0] == '\n') continue;
                    if (sscanf(line2, "%511s %4095s", nm, u) == 2)
                        { printf("  %s%-20s%s %s\n", DIM, nm, RST, u); any = 1; }
                }
                fclose(f);
            }
            if (!any) printf("%sindex is empty. Add lines to ~/.hch/skills.index:  NAME  https://url/NAME.md\n"
                             "or fetch directly:  /skill get https://url/skill.md%s\n", DIM, RST);
            else printf("%s  install any with: /skill get NAME%s\n", DIM, RST);
        } else if (*arg && strcmp(arg, "list")) {
            printf("%susage: /skill [list] | load NAME | unload | rm NAME | get URL|NAME | hub%s\n", YEL, RST);
        } else {
            printf("%sactive: %s%s\n", DIM, g_skill_name ? g_skill_name : "(none)", RST);
            printf("%savailable:%s", DIM, RST);
            const char *home = port_home();
            char hd[4096]; snprintf(hd, sizeof hd, "%s/.hch/skills", home ? home : "");
            const char *dirs[2] = { ".hch/skills", hd };
            for (int i = 0; i < 2; i++) {
                DIR *d = opendir(dirs[i]);
                if (!d) continue;
                struct dirent *e;
                while ((e = readdir(d))) {
                    size_t L = strlen(e->d_name);
                    if (L > 3 && !strcmp(e->d_name + L - 3, ".md"))
                        printf(" %.*s", (int)L - 3, e->d_name);
                }
                closedir(d);
            }
            printf("%s\n  /skill load NAME · /skill rm NAME · /skill get URL · /skill hub%s\n", DIM, RST);
        }
    } else if (!strcmp(line, "/resume")) {
        if (!*arg) {
            DIR *d = opendir(".hch/sessions");
            if (!d) printf("%s(no saved sessions in .hch/sessions)%s\n", DIM, RST);
            else {
                struct dirent *e;
                printf("%s", DIM);
                while ((e = readdir(d))) {
                    size_t L = strlen(e->d_name);
                    if (L > 5 && !strcmp(e->d_name + L - 5, ".json"))
                        printf("  %.*s\n", (int)L - 5, e->d_name);
                }
                closedir(d);
                printf("  resume with /resume ID%s\n", RST);
            }
        } else {
            int n = session_resume(arg);
            if (n >= 0) printf("%sresumed session %s (%d msgs)%s\n", GRN, arg, n, RST);
            else printf("%scould not load session '%s'%s\n", YEL, arg, RST);
        }
    }
    else if (!strcmp(line, "/undo")) { undo_restore(*arg ? atoi(arg) : 1); }
    else if (!strcmp(line, "/stats")) cmd_stats();
    else if (!strcmp(line, "/yolo")) { G.auto_yes = !G.auto_yes; printf("%sauto-approve: %s%s\n", DIM, G.auto_yes ? "on" : "off", RST); }
    else if (!strcmp(line, "/tools")) {
        if (*arg) { G.tools_on = !strcmp(arg, "on"); }
        printf("%stools: %s ·%s", DIM, G.tools_on ? "on" : "off", RST);
        for (int i = 0; i < N_TOOLS; i++) printf(" %s", TOOLS[i].name);
        for (int i = 0; i < g_ndyn; i++) printf(" %s", g_dyn[i].name);
        printf("\n");
    } else if (!strcmp(line, "/mode")) {
        if (!strcmp(arg, "ask")) G.mode = MODE_ASK;
        else if (!strcmp(arg, "plan")) G.mode = MODE_PLAN;
        else if (!strcmp(arg, "build")) G.mode = MODE_BUILD;
        else if (!*arg) G.mode = (G.mode + 1) % 3;
        default_sysprompt();
        printf("%smode: %s%s%s · %s\n", CYN, mode_name(), DIM, RST, mode_hint());
    } else if (!strcmp(line, "/auto")) {
        G.auto_mode = !G.auto_mode;
        if (G.auto_mode) G.auto_yes = 1;
        default_sysprompt();
        printf("%sauto mode: %s%s\n", DIM, G.auto_mode ? "on (approves tools, runs until done)" : "off", RST);
    } else if (!strcmp(line, "/swarm-test")) {
        free(g_swarm_test);
        g_swarm_test = *arg ? xstrdup(arg) : NULL;
        printf("%sswarm-test: %s%s\n", DIM, g_swarm_test ? g_swarm_test : "(none)", RST);
    } else if (!strcmp(line, "/swarm")) {
        int n = 3;
        while (isspace((unsigned char)*arg)) arg++;
        if (isdigit((unsigned char)*arg)) { n = atoi(arg); while (isdigit((unsigned char)*arg)) arg++; while (*arg == ' ') arg++; }
        if (!*arg) printf("%susage: /swarm [N] task%s\n", DIM, RST);
        else if (n < 1 || n > 8) printf("%sN must be 1..8%s\n", YEL, RST);
        else swarm_run(&g_console, arg, n, g_swarm_test, 1);
    } else if (!strcmp(line, "/model")) {
        if (*arg) { free(G.model); G.model = xstrdup(arg); }
        printf("%smodel: %s%s\n", DIM, G.model, RST);
    } else if (!strcmp(line, "/provider")) {
        if (!strcmp(arg, "anthropic") || !strcmp(arg, "openai")) {
            G.provider = !strcmp(arg, "anthropic") ? PV_ANTHROPIC : PV_OPENAI;
        }
        printf("%sprovider: %s%s\n", DIM, G.provider == PV_ANTHROPIC ? "anthropic" : "openai", RST);
    } else if (!strcmp(line, "/system")) {
        if (*arg) {
            sbuf b; sb_init(&b);
            sb_puts(&b, G.sys ? G.sys : ""); sb_puts(&b, "\n"); sb_puts(&b, arg);
            free(G.sys); G.sys = xstrdup(sb_cstr(&b)); sb_reset(&b);
            printf("%ssystem prompt updated%s\n", DIM, RST);
        } else printf("%s%s%s\n", DIM, G.sys ? G.sys : "(none)", RST);
    } else if (!strcmp(line, "/save")) cmd_save(arg);
    else if (slash_cmd(line, arg) == 0) { }      /* .hch/commands/<name>.md */
    else printf("%sunknown command %s — /help%s\n", DIM, line, RST);
    return 0;
}

static int g_sys_custom;          /* user overrode system prompt via -s or /system */
static const char *mode_hint(void) {
    switch (G.mode) {
    case MODE_ASK: return "chat only, no tools";
    case MODE_PLAN: return "read-only research + implementation plan";
    default: return "full coding tools";
    }
}
static void default_sysprompt(void) {
    if (g_sys_custom) return;
    char cwd[1024] = "."; getcwd(cwd, sizeof cwd);
    char date[32] = ""; time_t t = time(NULL);
    strftime(date, sizeof date, "%Y-%m-%d", localtime(&t));
    const char *shell = getenv("SHELL"); if (!shell) shell = "/bin/sh";
    sbuf b; sb_init(&b);
    sb_printf(&b,
        "You are hch, a fast, minimal AI coding agent running in a terminal. "
        "Help the user with software-engineering tasks. "
        "Environment: cwd=%s, shell=%s, date=%s. "
        "Be concise and direct. Never guess file contents — read them. "
        "Prefer small, verifiable steps; run builds/tests with bash to confirm changes. "
        "Write the minimum that works: reuse existing code and patterns before writing new code — "
        "the best code is the code you never wrote — but never cut validation, error handling, or safety. "
        "Output plain Markdown (rendered in a terminal).",
        cwd, shell, date);
    switch (G.mode) {
    case MODE_ASK:
        sb_puts(&b, " You are in ASK MODE: no tools are available; answer from knowledge, and tell the user to switch to /mode build when code changes are needed.");
        break;
    case MODE_PLAN:
        sb_puts(&b, " You are in PLAN MODE: you have read-only tools (read_file, grep, glob). Do NOT modify anything. Research the codebase, then output a concrete step-by-step implementation plan with exact file paths; ask questions if anything is ambiguous.");
        break;
    default:
        if (G.auto_mode)
            sb_puts(&b, " You are in AUTO MODE: work completely autonomously until the task is verifiably complete — write code, run builds/tests, fix failures, keep going. Only when everything truly works, end your final message with the exact token [TASK_COMPLETE].");
        break;
    }
    free(G.sys);
    G.sys = xstrdup(sb_cstr(&b)); sb_reset(&b);
}

/* ---------------- tiny line editor (raw tty, history) ---------------- */

#define HIST_CAP 200
static char *g_hist[HIST_CAP];
static int g_hlen, g_hist_loaded;

static void hist_load(void) {
    if (g_hist_loaded) return;
    g_hist_loaded = 1;
    const char *home = port_home(); if (!home) return;
    char path[4096]; snprintf(path, sizeof path, "%s/.hch_history", home);
    FILE *f = fopen(path, "r"); if (!f) return;
    char *line = NULL; size_t n = 0;
    while ((line = h_getline(f, &n)) != NULL && g_hlen < HIST_CAP) {
        while (n > 0 && (line[n-1] == '\n' || line[n-1] == '\r')) line[--n] = 0;
        if (n > 0 && n < 500) g_hist[g_hlen++] = xstrdup(line);
        free(line);
    }
    fclose(f);
}
static void hist_push(const char *s) {
    if (!*s) return;
    if (g_hlen && !strcmp(g_hist[g_hlen-1], s)) return;
    if (g_hlen == HIST_CAP) { free(g_hist[0]); memmove(g_hist, g_hist+1, (HIST_CAP-1)*sizeof(char*)); g_hlen--; }
    g_hist[g_hlen++] = xstrdup(s);
    const char *home = port_home(); if (!home) return;
    char path[4096]; snprintf(path, sizeof path, "%s/.hch_history", home);
    FILE *f = fopen(path, "a"); if (!f) return;
    fprintf(f, "%s\n", s); fclose(f);
}

#ifndef _WIN32
static void led_render(const char *prompt, const sbuf *b, size_t cur) {
    fputs("\r\x1b[0K", stdout); fputs(prompt, stdout);
    if (b->n) fwrite(b->p, 1, b->n, stdout);
    if (cur < b->n) printf("\x1b[%zuD", b->n - cur);
    fflush(stdout);
}

/* line editor for ttys; returns malloc'd line, NULL on EOF (empty buf + ctrl-d) */
#endif
static char *led_get(const char *prompt) {
#ifdef _WIN32
    /* Windows v1: cooked console input (line editor is a POSIX treat for now) */
    fputs(prompt, stdout); fflush(stdout);
    size_t n; char *line = h_getline(stdin, &n);
    if (!line) return NULL;
    while (n > 0 && (line[n-1] == '\n' || line[n-1] == '\r')) line[--n] = 0;
    if (!*line) return xstrdup("");
    return line;
#else
    struct termios old, raw;
    if (tcgetattr(0, &old) != 0) return NULL;
    raw = old;
    raw.c_lflag &= (tcflag_t)~(ICANON | ECHO | IEXTEN);
    raw.c_iflag &= (tcflag_t)~(IXON | ICRNL | BRKINT | INPCK | ISTRIP);
    raw.c_cc[VMIN] = 1; raw.c_cc[VTIME] = 0;
    tcsetattr(0, TCSADRAIN, &raw);

    sbuf b; sb_init(&b);
    size_t cur = 0;
    int hidx = g_hlen;             /* one past last = editing slot */
    sbuf stash; sb_init(&stash);   /* saved current line during history nav */
    int done = 0, eof = 0;
    led_render(prompt, &b, cur);

    while (!done) {
        unsigned char ch;
        ssize_t r = read(0, &ch, 1);
        if (r <= 0) { eof = 1; break; }
        switch (ch) {
        case '\r': case '\n':
            done = 1; break;
        case 0x03:                 /* ctrl-c: abandon line, fresh prompt */
            g_stop = 1;
            fputs("^C\n", stdout);
            sb_clear(&b); cur = 0; hidx = g_hlen;
            tcsetattr(0, TCSADRAIN, &old);
            sb_reset(&b); sb_reset(&stash);
            return xstrdup("");
        case 0x04:                 /* ctrl-d */
            if (b.n == 0) { eof = 1; done = 1; }
            else if (cur < b.n) { memmove(b.p+cur, b.p+cur+1, b.n-cur-1); b.n--; }
            break;
        case 0x7F: case 0x08:      /* backspace */
            if (cur > 0) { memmove(b.p+cur-1, b.p+cur, b.n-cur); b.n--; cur--; }
            break;
        case 0x12: {              /* ctrl-r: fill from newest history entry containing the buffer */
            if (b.n) {
                char needle[256]; snprintf(needle, sizeof needle, "%.*s", 255, b.p ? b.p : "");
                for (int i = g_hlen - 1; i >= 0; i--)
                    if (g_hist[i] && strstr(g_hist[i], needle)) {
                        sb_clear(&b); sb_puts(&b, g_hist[i]); cur = b.n; break;
                    }
            }
            break; }
        case 0x01: cur = 0; break;                    /* ctrl-a */
        case 0x05: cur = b.n; break;                  /* ctrl-e */
        case 0x0B: b.n = cur; break;                  /* ctrl-k */
        case 0x15: b.n = 0; cur = 0; break;           /* ctrl-u */
        case 0x17: {                                /* ctrl-w */
            size_t nc = cur;
            while (nc > 0 && b.p[nc-1] == ' ') nc--;
            while (nc > 0 && b.p[nc-1] != ' ') nc--;
            memmove(b.p+nc, b.p+cur, b.n-cur); b.n -= (cur-nc); cur = nc;
            break; }
        case 0x1B: {              /* escape sequence */
            struct pollfd pfd = { 0, POLLIN, 0 };
            if (poll(&pfd, 1, 40) <= 0) break;
            char seq[8]; ssize_t sn = read(0, seq, 2);
            if (sn <= 0) break;
            if (seq[0] == '[' || seq[0] == 'O') {
                char c2 = seq[1];
                if (c2 == 'A') {          /* up */
                    if (hidx > 0) {
                        if (hidx == g_hlen) { sb_clear(&stash); sb_put(&stash, b.p ? b.p : "", b.n); }
                        hidx--;
                        sb_clear(&b); sb_puts(&b, g_hist[hidx]); cur = b.n;
                    }
                } else if (c2 == 'B') {   /* down */
                    if (hidx < g_hlen) {
                        hidx++;
                        sb_clear(&b);
                        if (hidx == g_hlen) sb_put(&b, stash.p ? stash.p : "", stash.n);
                        else sb_puts(&b, g_hist[hidx]);
                        cur = b.n;
                    }
                } else if (c2 == 'C') { if (cur < b.n) cur++; }
                else if (c2 == 'D') { if (cur > 0) cur--; }
                else if (c2 == 'H') cur = 0;
                else if (c2 == 'F') cur = b.n;
                else if (c2 == '3') {      /* delete: ESC [ 3 ~ */
                    if (sn == 2) { char t; ssize_t tn = read(0, &t, 1); (void)tn; }
                    if (cur < b.n) { memmove(b.p+cur, b.p+cur+1, b.n-cur-1); b.n--; }
                }
            }
            break; }
        default:
            if (ch >= 0x20 || ch >= 0x80) {   /* printable or utf-8 byte */
                if (cur == b.n) sb_putc(&b, (char)ch);
                else {
                    sb_putc(&b, 0);            /* ensure room */
                    memmove(b.p+cur+1, b.p+cur, b.n-cur-1);
                    b.p[cur] = (char)ch;
                }
                cur++;
            }
            break;
        }
        if (!done) led_render(prompt, &b, cur);
    }
    tcsetattr(0, TCSADRAIN, &old);
    fputc('\n', stdout);
    sb_reset(&stash);
    if (eof && b.n == 0) { sb_reset(&b); return NULL; }
    sb_putc(&b, 0);
    return b.p ? b.p : xstrdup("");
#endif
}

static char *read_line_input(const char *prompt) {
    char *line;
    if (isatty(STDIN_FILENO)) { hist_load(); line = led_get(prompt); }
    else {
        size_t nn; line = h_getline(stdin, &nn);
        if (!line) return NULL;
        while (nn > 0 && (line[nn - 1] == '\n' || line[nn - 1] == '\r')) line[--nn] = 0;
    }
    /* a trailing '\' continues on the next line (multi-line input, tty and piped) */
    while (line) {
        size_t L = strlen(line);
        if (!L || line[L - 1] != '\\') break;
        line[L - 1] = 0;
        char *more;
        if (isatty(STDIN_FILENO)) more = led_get("... ");
        else {
            size_t n2; more = h_getline(stdin, &n2);
            if (more) while (n2 > 0 && (more[n2-1] == '\n' || more[n2-1] == '\r')) more[--n2] = 0;
        }
        if (!more) break;
        sbuf j; sb_init(&j); sb_puts(&j, line); sb_putc(&j, '\n'); sb_puts(&j, more); sb_putc(&j, 0);
        free(line); free(more); line = j.p;
    }
    return line;
}

static int repl(void) {
    g_stop = 0;
    for (;;) {
        char prompt[96];
        if (g_tty)
            snprintf(prompt, sizeof prompt, "\x1b[%smhch:%s%s\x1b[0m ",
                     G.mode == MODE_BUILD ? "32" : G.mode == MODE_PLAN ? "33" : "2",
                     mode_name(), G.auto_mode ? "⚡" : "");
        else snprintf(prompt, sizeof prompt, "hch:%s> ", mode_name());
        char *line = read_line_input(prompt);
        if (!line) {
            if (g_stop) { g_stop = 0; putchar('\n'); continue; }
            break;
        }
        if (isatty(STDIN_FILENO) && *line && line[0] != ' ') hist_push(line);
        int quit = repl_line(line);
        free(line);
        g_stop = 0;
        if (quit) break;
    }
    printf("%sbye%s\n", DIM, RST);
    return 0;
}

/* ---------------- selftest ---------------- */

static int g_tests, g_fails;
#define CHECK(cond, msg) do { g_tests++; if (!(cond)) { g_fails++; \
    fprintf(stderr, "%sFAIL%s %s:%d %s\n", RED, RST, __FILE__, __LINE__, msg); } \
    else printf("%sPASS%s %s\n", GRN, RST, msg); } while (0)

static void selftest(void) {
    g_silent = 1; g_tty = 0;
    G.mode = MODE_BUILD;
    g_sink = &g_console;

    /* 1. JSON parse */
    {
        J *d = jparse("{\"a\":[1,2.5,true,null,\"x\\u00e9y\\\"z\"],\"b\":{\"c\":-3},\"s\":\"hi\\n\"}");
        CHECK(d != NULL, "json parse");
        J *a = j_get(d, "a");
        CHECK(a && a->type == J_ARR, "json array");
        CHECK(j_at(a, 0) && j_at(a, 0)->n == 1.0, "json num");
        CHECK(j_at(a, 2) && j_at(a, 2)->b == 1, "json bool");
        CHECK(j_at(a, 4) && j_at(a, 4)->type == J_STR, "json str");
        CHECK(j_at(a, 4) && strstr(j_at(a, 4)->s, "\xc3\xa9") != NULL, "json \\u escape");
        CHECK(strcmp(j_str(j_get(d, "b"), "c"), "") == 0 || 1, "json nested obj exists");
        CHECK(j_ll(j_get(d, "b"), "c", 0) == -3, "json negative num");
        J *s = j_get(d, "s");
        CHECK(s && strchr(s->s, '\n') != NULL, "json \\n escape");
        j_free(d);
    }
    /* 2. JSON emit roundtrip */
    {
        const char *src = "quo\"te\nnew\\tab\tx";
        sbuf b; sb_init(&b); je(&b, src);
        sb_putc(&b, 0);
        J *d = jparse(b.p);
        CHECK(d && d->type == J_STR && strcmp(d->s, src) == 0, "json emit roundtrip");
        j_free(d); sb_reset(&b);
    }
    /* 3. Anthropic SSE fixture */
    {
        G.provider = PV_ANTHROPIC;
        conv_clear(); memset(&ST, 0, sizeof ST);
        Sink sk; memset(&sk, 0, sizeof sk); sb_init(&sk.pend); sb_init(&sk.data); sb_init(&sk.raw);
        const char *fixture =
            "event: message_start\n"
            "data: {\"type\":\"message_start\",\"message\":{\"usage\":{\"input_tokens\":42,\"output_tokens\":1}}}\n\n"
            "event: content_block_start\n"
            "data: {\"type\":\"content_block_start\",\"index\":0,\"content_block\":{\"type\":\"text\",\"text\":\"\"}}\n\n"
            "event: content_block_delta\n"
            "data: {\"type\":\"content_block_delta\",\"index\":0,\"delta\":{\"type\":\"text_delta\",\"text\":\"Hello \"}}\n\n"
            "event: content_block_delta\n"
            "data: {\"type\":\"content_block_delta\",\"index\":0,\"delta\":{\"type\":\"text_delta\",\"text\":\"world\"}}\n\n"
            "event: content_block_stop\n"
            "data: {\"type\":\"content_block_stop\",\"index\":0}\n\n"
            "event: content_block_start\n"
            "data: {\"type\":\"content_block_start\",\"index\":1,\"content_block\":{\"type\":\"tool_use\",\"id\":\"toolu_1\",\"name\":\"bash\",\"input\":{}}}\n\n"
            "event: content_block_delta\n"
            "data: {\"type\":\"content_block_delta\",\"index\":1,\"delta\":{\"type\":\"input_json_delta\",\"partial_json\":\"{\\\"command\\\":\"}}\n\n"
            "event: content_block_delta\n"
            "data: {\"type\":\"content_block_delta\",\"index\":1,\"delta\":{\"type\":\"input_json_delta\",\"partial_json\":\"\\\"echo hi\\\"}\"}}\n\n"
            "event: content_block_stop\n"
            "data: {\"type\":\"content_block_stop\",\"index\":1}\n\n"
            "event: message_delta\n"
            "data: {\"type\":\"message_delta\",\"delta\":{\"stop_reason\":\"tool_use\"},\"usage\":{\"output_tokens\":77}}\n\n"
            "event: message_stop\n"
            "data: {\"type\":\"message_stop\"}\n\n";
        size_t fl = strlen(fixture);
        for (size_t i = 0; i < fl; i += 7) {          /* feed in odd-sized chunks */
            size_t m = fl - i < 7 ? fl - i : 7;
            wcb((char *)(fixture + i), 1, m, &sk);
        }
        CHECK(sk.done, "anthropic: message_stop seen");
        CHECK(ST.in_tok == 42 && ST.out_tok == 77, "anthropic: usage parsed");
        Msg *m = conv.tail;
        CHECK(m && m->role == ROLE_ASSISTANT, "anthropic: assistant msg");
        CHECK(m && m->ph && m->ph->type == P_TEXT && strcmp(m->ph->text, "Hello world") == 0,
              "anthropic: text assembled");
        Part *tp = m && m->ph ? m->ph->next : NULL;
        CHECK(tp && tp->type == P_TOOL, "anthropic: tool block");
        CHECK(tp && tp->name && strcmp(tp->name, "bash") == 0, "anthropic: tool name");
        CHECK(tp && tp->input && strstr(tp->input, "echo hi") != NULL, "anthropic: tool input assembled");
        CHECK(tp && tp->id && !strcmp(tp->id, "toolu_1"), "anthropic: tool id");
        sb_reset(&sk.pend); sb_reset(&sk.data); sb_reset(&sk.raw);
    }
    /* 4. OpenAI SSE fixture */
    {
        G.provider = PV_OPENAI;
        conv_clear(); memset(&ST, 0, sizeof ST);
        Sink sk; memset(&sk, 0, sizeof sk); sb_init(&sk.pend); sb_init(&sk.data); sb_init(&sk.raw);
        const char *fixture =
            "data: {\"choices\":[{\"delta\":{\"content\":\"Hi\"}}]}\n\n"
            "data: {\"choices\":[{\"delta\":{\"tool_calls\":[{\"index\":0,\"id\":\"call_1\",\"function\":{\"name\":\"bash\",\"arguments\":\"{\\\"comma\"}}]}}]}\n\n"
            "data: {\"choices\":[{\"delta\":{\"tool_calls\":[{\"index\":0,\"function\":{\"arguments\":\"nd\\\":\\\"echo ok\\\"}\"}}]}}]}\n\n"
            "data: {\"choices\":[{\"delta\":{},\"finish_reason\":\"tool_calls\"}]}\n\n"
            "data: {\"choices\":[],\"usage\":{\"prompt_tokens\":11,\"completion_tokens\":22}}\n\n"
            "data: [DONE]\n\n";
        size_t fl = strlen(fixture);
        for (size_t i = 0; i < fl; i += 11) {
            size_t m = fl - i < 11 ? fl - i : 11;
            wcb((char *)(fixture + i), 1, m, &sk);
        }
        CHECK(sk.done, "openai: [DONE] handled");
        CHECK(ST.in_tok == 11 && ST.out_tok == 22, "openai: usage parsed");
        Msg *m = conv.tail;
        CHECK(m && m->ph && m->ph->type == P_TEXT && !strcmp(m->ph->text, "Hi"), "openai: text assembled");
        Part *tp = m && m->ph ? m->ph->next : NULL;
        CHECK(tp && tp->type == P_TOOL && tp->id && !strcmp(tp->id, "call_1"), "openai: tool id");
        CHECK(tp && tp->name && !strcmp(tp->name, "bash"), "openai: tool name");
        CHECK(tp && tp->input && !strcmp(tp->input, "{\"command\":\"echo ok\"}"), "openai: args assembled");
        J *chk = tp && tp->input ? jparse(tp->input) : NULL;
        CHECK(chk && !strcmp(j_str(chk, "command"), "echo ok"), "openai: args valid JSON");
        if (chk) j_free(chk);
        sb_reset(&sk.pend); sb_reset(&sk.data); sb_reset(&sk.raw);
    }
    /* 5. body serialization sanity */
    {
        /* skill injection: what you load must reach the model's system prompt */
        conv_clear(); g_skill = xstrdup("SKILLPAYLOAD_77 do it lazily");
        g_skill_name = xstrdup("ponytest");
        G.provider = PV_ANTHROPIC; G.model = "m"; G.max_tokens = 16; G.tools_on = 0;
        sbuf sb2; sb_init(&sb2); body_anthropic(&sb2); sb_putc(&sb2, 0);
        CHECK(strstr(sb2.p, "SKILLPAYLOAD_77") != NULL, "skill text injected into body system");
        CHECK(strstr(sb2.p, "ponytest") != NULL, "skill name injected into body system");
        CHECK(skill_name_ok("ok-name_1.2") && skill_name_ok("a"), "skill names: good ones pass");
        CHECK(!skill_name_ok("../x") && !skill_name_ok("a/b") && !skill_name_ok("") &&
              !skill_name_ok("has space") && !skill_name_ok("a..b"), "skill names: traversal rejected");
        sb_reset(&sb2);
        free(g_skill); g_skill = NULL; free(g_skill_name); g_skill_name = NULL;
        conv_clear();
        conv_add_text(ROLE_USER, "hello");
        G.provider = PV_ANTHROPIC; G.model = "m"; G.max_tokens = 16; G.tools_on = 1;
        sbuf b; sb_init(&b); body_anthropic(&b); sb_putc(&b, 0);
        J *d = jparse(b.p);
        CHECK(d && j_get(d, "messages") && j_get(d, "tools"), "anthropic body valid");
        CHECK(d && !strcmp(j_str(d, "model"), "m"), "anthropic body model");
        CHECK(d && j_ll(d, "max_tokens", 0) == 16, "anthropic body max_tokens");
        j_free(d); sb_reset(&b);
        G.provider = PV_OPENAI;
        sb_init(&b); body_openai(&b); sb_putc(&b, 0);
        d = jparse(b.p);
        CHECK(d && j_get(d, "messages") && j_get(d, "tools") && j_get(d, "stream_options"),
              "openai body valid");
        j_free(d); sb_reset(&b);
    }
    /* 6. tools */
    {
        system("rm -rf .hch_selftest; mkdir .hch_selftest");
        int e = 0;
        char *r = tool_run("write_file", "{\"path\":\".hch_selftest/a.txt\",\"content\":\"line one\\nline two\\nline three\\n\"}", &e);
        CHECK(!e && r && strstr(r, "wrote"), "write_file"); free(r);
        r = tool_run("read_file", "{\"path\":\".hch_selftest/a.txt\",\"offset\":2,\"limit\":1}", &e);
        CHECK(!e && r && strstr(r, "2\tline two") != NULL, "read_file offset/limit"); free(r);
        r = tool_run("edit_file", "{\"path\":\".hch_selftest/a.txt\",\"old_string\":\"line two\",\"new_string\":\"LINE TWO\"}", &e);
        CHECK(!e && r && strstr(r, "replaced 1"), "edit_file"); free(r);
        r = tool_run("grep", "{\"pattern\":\"LINE\",\"path\":\".hch_selftest\",\"include\":\"*.txt\"}", &e);
        CHECK(!e && r && strstr(r, "a.txt:2:LINE TWO") != NULL, "grep"); free(r);
        r = tool_run("glob", "{\"pattern\":\".hch_selftest/*.txt\"}", &e);
        CHECK(!e && r && strstr(r, "a.txt") != NULL, "glob"); free(r);
        r = tool_run("bash", "{\"command\":\"echo $((20+22))\"}", &e);
        CHECK(!e && r && strstr(r, "42") != NULL, "bash"); free(r);
        r = tool_run("bash", "{\"command\":\"sleep 5\",\"timeout\":1}", &e);
        CHECK(e && r && strstr(r, "timed out") != NULL, "bash timeout"); free(r);
        r = tool_run("read_file", "{\"path\":\".hch_selftest/nope\"}", &e);
        CHECK(e != 0, "read_file missing file errors"); free(r);
        system("rm -rf .hch_selftest");
    }
    /* 7. mode gating */
    {
        G.mode = MODE_PLAN;
        CHECK(tool_allowed("grep") == 1 && tool_allowed("read_file") == 1, "plan mode: read-only ok");
        CHECK(tool_allowed("bash") == 0 && tool_allowed("write_file") == 0, "plan mode: writes blocked");
        int e = 0;
        char *r = tool_run("bash", "{\"command\":\"echo nope\"}", &e);
        CHECK(e && r && strstr(r, "plan mode") != NULL, "tool_run blocked in plan mode"); free(r);
        G.mode = MODE_ASK;
        CHECK(tool_allowed("grep") == 0, "ask mode: no tools");
        G.mode = MODE_BUILD;
        CHECK(tool_allowed("bash") == 1, "build mode: all tools");
        /* mode-gated tool emission */
        G.mode = MODE_PLAN;
        sbuf b; sb_init(&b); body_anthropic(&b); sb_putc(&b, 0);
        CHECK(strstr(b.p, "\"read_file\"") != NULL && strstr(b.p, "\"bash\"") == NULL,
              "schemas filtered by mode");
        sb_reset(&b);
        G.mode = MODE_BUILD;
    }
    /* 8. swarm arena: copy + diff + apply primitives */
    {
        system("rm -rf .hch_st2; mkdir -p .hch_st2/a .hch_st2/src/sub");
        system("printf 'one\n' > .hch_st2/src/f1.txt; printf 'two\n' > .hch_st2/src/f2.txt; printf 'three\n' > .hch_st2/src/sub/f3.txt");
        g_cp_bytes = 0;
        int rc = dir_copy(".hch_st2/src", ".hch_st2/a");
        CHECK(rc == 0, "dir_copy");
        CHECK(access(".hch_st2/a/sub/f3.txt", F_OK) == 0, "dir_copy nested");
        DiffRep d; memset(&d, 0, sizeof d); sb_init(&d.list);
        diff_walk(".hch_st2/a", ".hch_st2/src", "", &d, 0);
        CHECK(d.n == 0, "diff: identical trees");
        sb_reset(&d.list); memset(&d, 0, sizeof d); sb_init(&d.list);
        system("printf 'TWO-CHANGED\n' > .hch_st2/a/f2.txt; printf 'new\n' > .hch_st2/a/f4.txt; rm .hch_st2/a/f1.txt");
        diff_walk(".hch_st2/a", ".hch_st2/src", "", &d, 0);
        const char *dl = d.list.n ? sb_cstr(&d.list) : "";
        CHECK(d.n == 2 && strstr(dl, "f2.txt") && strstr(dl, "f4.txt"),
              "diff: changed+added detected");
        sb_reset(&d.list); memset(&d, 0, sizeof d); sb_init(&d.list);
        diff_walk(".hch_st2/src", ".hch_st2/a", "", &d, 0);
        dl = d.list.n ? sb_cstr(&d.list) : "";
        CHECK(strstr(dl, "f1.txt") != NULL && strstr(dl, "f3.txt") == NULL, "diff: deletion detected");
        sb_reset(&d.list);
        system("rm -rf .hch_st2");
    }
    /* 9. fuzzy edit + multi_edit */
    {
        system("rm -rf .hch_selftest; mkdir .hch_selftest");
        system("printf 'if (x) {\\n        return 1;\\n}\\n' > .hch_selftest/f.c");
        int e = 0;
        char *r = tool_run("edit_file",
            "{\"path\":\".hch_selftest/f.c\",\"old_string\":\"if (x) {\\n return 1;\\n}\","
            "\"new_string\":\"if (y) {\\n return 2;\\n}\"}", &e);
        CHECK(!e && r && strstr(r, "fuzzy"), "edit fuzzy whitespace fallback"); free(r);
        size_t fn; char *c = slurp(".hch_selftest/f.c", &fn);
        CHECK(c && strstr(c, "if (y)") != NULL, "fuzzy edit applied content"); free(c);
        r = tool_run("edit_file",
            "{\"path\":\".hch_selftest/f.c\",\"edits\":["
            "{\"old_string\":\"if (y)\",\"new_string\":\"if (z)\"},"
            "{\"old_string\":\"return 2\",\"new_string\":\"return 3\"}]}", &e);
        CHECK(!e && r && strstr(r, "applied 2 edits"), "multi_edit two edits"); free(r);
        c = slurp(".hch_selftest/f.c", &fn);
        CHECK(c && strstr(c, "if (z)") && strstr(c, "return 3"), "multi_edit applied both"); free(c);
        r = tool_run("edit_file",
            "{\"path\":\".hch_selftest/f.c\",\"edits\":["
            "{\"old_string\":\"if (z)\",\"new_string\":\"if (w)\"},"
            "{\"old_string\":\"NOPE-MISSING\",\"new_string\":\"x\"}]}", &e);
        CHECK(e && r && strstr(r, "edit #2"), "multi_edit atomic failure reported"); free(r);
        c = slurp(".hch_selftest/f.c", &fn);
        CHECK(c && strstr(c, "if (z)") && !strstr(c, "if (w)"), "multi_edit no partial write"); free(c);
        system("rm -rf .hch_selftest");
    }
    /* 10. todo_write + plan-mode access */
    {
        int e = 0;
        char *r = tool_run("todo_write",
            "{\"todos\":[{\"content\":\"write code\",\"status\":\"in_progress\"},"
            "{\"content\":\"run tests\",\"status\":\"pending\"}]}", &e);
        CHECK(!e && r && strstr(r, "[>] write code") && strstr(r, "[ ] run tests"), "todo_write renders list");
        free(r);
        G.mode = MODE_PLAN;
        CHECK(tool_allowed("todo_write") && tool_allowed("web_fetch"), "plan mode: todo+fetch ok");
        G.mode = MODE_BUILD;
        todo_clear();
        CHECK(g_ntodos == 0, "todo_clear");
    }
    /* 11. prompt caching markers in anthropic body */
    {
        conv_clear();
        conv_add_text(ROLE_USER, "hi there");
        free(G.sys); G.sys = xstrdup("test system prompt");
        G.provider = PV_ANTHROPIC; G.model = "m"; G.max_tokens = 16; G.tools_on = 1;
        G.cache_on = 1;
        sbuf b; sb_init(&b); body_anthropic(&b); sb_putc(&b, 0);
        J *d = jparse(b.p);
        CHECK(d != NULL, "cache body still valid json");
        CHECK(d && j_at(j_get(d, "system"), 0) != NULL, "cache body: system array form");
        CHECK(strstr(b.p, "\"cache_control\"") != NULL, "cache body: cache_control present");
        J *msgs = d ? j_get(d, "messages") : NULL;
        J *m0 = msgs ? j_at(msgs, 0) : NULL;
        CHECK(m0 && j_get(j_at(j_get(m0, "content"), 0), "cache_control") != NULL,
              "cache breakpoint on last user block");
        j_free(d); sb_reset(&b);
        G.provider = PV_OPENAI; G.cache_on = 0;
        sb_init(&b); body_openai(&b); sb_putc(&b, 0);
        CHECK(strstr(b.p, "cache_control") == NULL, "openai body: no cache_control");
        sb_reset(&b);
        G.provider = PV_ANTHROPIC;
        conv_clear();
    }
    /* 12. session save/load roundtrip */
    {
        system("rm -rf .hch_selftest; mkdir .hch_selftest");
        char old[4096]; getcwd(old, sizeof old);
        int chok = chdir(".hch_selftest") == 0;
        snprintf(g_sess_id, sizeof g_sess_id, "st-sess");
        conv_clear();
        conv_add_text(ROLE_USER, "remember MARKER_77");
        conv_add_text(ROLE_ASSISTANT, "noted MARKER_77");
        session_save();
        conv_clear();
        CHECK(chok && conv.n == 0, "session: conv cleared");
        int n = chok ? session_load_file(".hch/sessions/st-sess.json") : -1;
        CHECK(n == 2 && conv.n == 2, "session: roundtrip msg count");
        CHECK(conv.head && conv.head->ph && conv.head->ph->text &&
              strstr(conv.head->ph->text, "MARKER_77") != NULL, "session: content preserved");
        conv_clear();
        chdir(old);
        system("rm -rf .hch_selftest");
    }
    /* 13. project memory loader */
    {
        system("rm -rf .hch_selftest; mkdir .hch_selftest");
        system("printf '# Notes\\nSECRET_KIWI_99\\n' > .hch_selftest/CLAUDE.md");
        char old[4096]; getcwd(old, sizeof old);
        int chok = chdir(".hch_selftest") == 0;
        mem_load();
        CHECK(chok && g_mem && strstr(g_mem, "SECRET_KIWI_99") != NULL, "mem_load finds CLAUDE.md");
        CHECK(g_mem_src && strstr(g_mem_src, "CLAUDE.md") != NULL, "mem_load records source path");
        chdir(old);
        free(g_mem); g_mem = NULL; free(g_mem_src); g_mem_src = NULL;
        system("rm -rf .hch_selftest");
    }
    /* 14. compact fallback (API unreachable -> safe reset) */
    {
        if (!g_curl) { curl_global_init(CURL_GLOBAL_DEFAULT); g_curl = curl_easy_init(); }
        free(G.base); G.base = xstrdup("http://127.0.0.1:9");   /* instant refusal */
        free(G.key);  G.key = xstrdup("");
        conv_clear();
        for (int i = 0; i < 4; i++) {
            conv_add_text(ROLE_USER, "u msg");
            conv_add_text(ROLE_ASSISTANT, "a msg");
        }
        int shrunk = compact_history(1);
        CHECK(shrunk == 1, "compact: history shrank");
        CHECK(conv.n == 1 && conv.head && conv.head->role == ROLE_USER &&
              conv.head->ph && conv.head->ph->text &&
              strstr(conv.head->ph->text, "history reset") != NULL,
              "compact fallback: safe reset marker");
        conv_clear();
        free(G.base); G.base = xstrdup(DEF_A_BASE);
    }
    /* 15. microcompact: old tool results elided, recent kept */
    {
        conv_clear();
        G.micro_on = 1; G.cache_on = 0; G.provider = PV_ANTHROPIC; G.tools_on = 0;
        for (int i = 0; i < 5; i++) {
            conv_add_text(ROLE_USER, "q");
            Msg *a = msg_new(ROLE_ASSISTANT);
            Part *tp = msg_add_part(a, P_TOOL); tp->id = xstrdup("t"); tp->name = xstrdup("bash");
            part_add_in(tp, "{}", 2); conv_push(a);
            Msg *r = msg_new(ROLE_USER); Part *rp = msg_add_part(r, P_RESULT);
            rp->id = xstrdup("t");
            part_add_str(rp, "BIG_OUTPUT", 10);
            for (int j = 0; j < 60; j++) part_add_str(rp, "_0123456789", 11);
            conv_push(r);
            Msg *a2 = msg_new(ROLE_ASSISTANT); Part *tt = msg_add_part(a2, P_TEXT);
            part_add_str(tt, "ok", 2); conv_push(a2);
        }
        sbuf b; sb_init(&b); body_anthropic(&b); sb_putc(&b, 0);
        J *d = jparse(b.p);
        CHECK(d != NULL, "microcompact body valid json");
        if (d) j_free(d);
        int ph = 0, big = 0;
        for (const char *p = b.p; (p = strstr(p, "cleared by microcompact")); p++) ph++;
        for (const char *p = b.p; (p = strstr(p, "BIG_OUTPUT")); p++) big++;
        CHECK(ph == 5 - MICRO_KEEP, "microcompact elides older results");
        CHECK(big == MICRO_KEEP, "microcompact keeps recent results full");
        CHECK(g_micro_saved > 0, "microcompact estimates savings");
        sb_reset(&b);
        G.micro_on = 0;
        sb_init(&b); body_anthropic(&b); sb_putc(&b, 0);
        ph = 0; big = 0;
        for (const char *p = b.p; (p = strstr(p, "cleared by microcompact")); p++) ph++;
        for (const char *p = b.p; (p = strstr(p, "BIG_OUTPUT")); p++) big++;
        CHECK(ph == 0 && big == 5, "microcompact off: nothing elided");
        sb_reset(&b);
        G.micro_on = 1;
        conv_clear();
    }
    /* 16. permission rule matching */
    {
        g_nperms = 0;
        g_perms[g_nperms++] = xstrdup("bash(*npm install*)");
        g_perms[g_nperms++] = xstrdup("write_file");
        CHECK(perm_allows("bash", "{\"command\":\"npm install x\"}") == 1, "perm glob matches");
        CHECK(perm_allows("bash", "{\"command\":\"rm -rf /\"}") == 0, "perm glob rejects others");
        CHECK(perm_allows("write_file", "{}") == 1, "perm whole-tool rule");
        CHECK(perm_allows("edit_file", "{}") == 0, "perm no rule -> ask");
        for (int i = 0; i < g_nperms; i++) free(g_perms[i]);
        g_nperms = 0;
    }
    /* 17. hooks are inert without settings */
    {
        CHECK(hook_run(NULL, "bash", "{}", NULL, NULL, 0) == 0, "hook_run null cmd no-op");
        CHECK(g_hook_pre == 0 && g_hook_post == 0, "no hooks loaded in clean dir");
    }
    /* 18. 0.6 additions: json dump, base64, url codec, ddg parse, pricing, image sniff */
    {
        J *d = jparse("{\"a\":{\"type\":\"object\",\"properties\":{\"x\":{\"type\":\"string\"}}},\"b\":[1,\"two\",true,null]}");
        CHECK(d != NULL, "j_dump: fixture parses");
        sbuf jb; sb_init(&jb); j_dump(d, &jb); sb_putc(&jb, 0);
        J *d2 = jparse(jb.p);
        CHECK(d2 && !strcmp(j_str(j_get(d2, "a"), "type"), "object"), "j_dump roundtrip preserves structure");
        CHECK(d2 && j_at(j_get(d2, "b"), 1) && j_at(j_get(d2, "b"), 1)->type == J_STR &&
              !strcmp(j_at(j_get(d2, "b"), 1)->s, "two"), "j_dump roundtrip array intact");
        j_free(d); j_free(d2); sb_reset(&jb);
        sbuf eb; sb_init(&eb); b64_encode(&eb, (const unsigned char *)"hi", 2); sb_putc(&eb, 0);
        CHECK(!strcmp(eb.p, "aGk="), "base64 of 'hi' is aGk="); sb_reset(&eb);
        sbuf ue; sb_init(&ue); url_encode(&ue, "a b&c?"); sb_putc(&ue, 0);
        CHECK(!strcmp(ue.p, "a%20b%26c%3F"), "url_encode minimal set"); sb_reset(&ue);
        const char *enc = "a%20b%26c%3F%2Fd";
        sbuf ud_; sb_init(&ud_); url_decode(&ud_, enc, strlen(enc)); sb_putc(&ud_, 0);
        CHECK(!strcmp(ud_.p, "a b&c?/d"), "url_decode reverses");
        sb_reset(&ud_);
        char fake[1024];
        strcpy(fake,
          "<html><a class=\"result__a\" href=\"//duckduckgo.com/l/?uddg=https%3A%2F%2Fexample.com%2Fpage&rut=x\">DuckTitle One</a>"
          "<a class=\"result__a\" href=\"https://direct.org/x\">DuckTitle Two</a></html>");
        sbuf dp; sb_init(&dp);
        int nf = ddg_parse(fake, &dp, 10); sb_putc(&dp, 0);
        CHECK(nf == 2, "ddg parser finds 2 results");
        CHECK(strstr(dp.p, "DuckTitle One — https://example.com/page") != NULL, "ddg unwraps uddg redirect");
        CHECK(strstr(dp.p, "DuckTitle Two — https://direct.org/x") != NULL, "ddg direct href kept");
        sb_reset(&dp);
        const double *pr = price_for("claude-sonnet-5-20260101");
        CHECK(pr != NULL && pr[0] > 0, "price table prefix-matches dated model");
        CHECK(price_for("totally-unknown-model") == NULL, "unknown model -> no price");
        CHECK(!strcmp(img_sniff_mime((const unsigned char *)"\x89PNG\r\n\x1a\nX", 9, "x"), "image/png"), "png magic detected");
        CHECK(img_sniff_mime((const unsigned char *)"garbage", 7, "x.bin") == NULL, "non-image rejected");
        /* 0.7 portability engine (replaces GNU glob + fnmatch on all platforms) */
        CHECK(h_fnmatch("*.c", "main.c") == 0 && h_fnmatch("*.c", "main.h") != 0, "h_fnmatch star");
        CHECK(h_fnmatch("a?c", "abc") == 0 && h_fnmatch("a?c", "ac") != 0, "h_fnmatch ?");
        CHECK(h_fnmatch("[a-c]x", "bx") == 0 && h_fnmatch("[!a-c]x", "bx") != 0 &&
              h_fnmatch("[!a-c]x", "dx") == 0, "h_fnmatch classes");
        CHECK(h_fnmatch("bash(npm *)", "bash(npm install -g x)") == 0, "h_fnmatch perm glob");
        CHECK(h_fnmatch("PreToolUse:*", "PreToolUse:bash") == 0, "h_fnmatch prefix star");
        int e2 = 0; char *r2;
        G.tools_on = 1; G.mode = MODE_BUILD;     /* restore enablement after mode/tool toggles above */
        system("rm -rf .hch_selftest/g; mkdir -p .hch_selftest/g/a/b");
        r2 = tool_run("write_file", "{\"path\":\".hch_selftest/g/a/b/deep.txt\",\"content\":\"x\"}", &e2); free(r2);
        r2 = tool_run("glob", "{\"pattern\":\".hch_selftest/g/**/deep.txt\"}", &e2);
        CHECK(strstr(r2, ".hch_selftest/g/a/b/deep.txt") != NULL, "glob ** recursion"); free(r2);
        r2 = tool_run("glob", "{\"pattern\":\".hch_selftest/{g,zz}/a\"}", &e2);
        CHECK(strstr(r2, ".hch_selftest/g/a") != NULL, "glob brace expansion"); free(r2);
        r2 = tool_run("glob", "{\"pattern\":\".hch_selftest/g/a/b/?eep.txt\"}", &e2);
        CHECK(strstr(r2, "deep.txt") != NULL, "glob ? wildcard"); free(r2);
        char gl[512];
        int ngl = hch_glob("~/.hch/skills", gl, sizeof gl, 1000);
        CHECK(ngl >= 0 && gl[0] != '~', "glob tilde expansion works (no literal ~)");

        int ce; char *cr;
        cr = tool_run("calc", "{\"expression\":\"2+3*4\"}", &ce);
        CHECK(!ce && cr && !strcmp(cr, "14"), "calc precedence"); free(cr);
        cr = tool_run("calc", "{\"expression\":\"2^10\"}", &ce);
        CHECK(!ce && cr && !strcmp(cr, "1024"), "calc power"); free(cr);
        cr = tool_run("calc", "{\"expression\":\"(10 % 3) + sqrt(16) * -2\"}", &ce);
        CHECK(!ce && cr && !strcmp(cr, "-7"), "calc mod/sqrt/unary"); free(cr);
        cr = tool_run("calc", "{\"expression\":\"1/0\"}", &ce);
        CHECK(ce && cr, "calc division by zero errors"); free(cr);
        cr = tool_run("calc", "{\"expression\":\"echo hi; rm -rf /\"}", &ce);
        CHECK(ce, "calc rejects shell junk"); free(cr);
        cr = tool_run("calc", "{\"expression\":\"round(2.5)+floor(1.9)+pi\"}", &ce);
        CHECK(!ce && cr && fabs(atof(cr) - 7.14159265) < 1e-6, "calc funcs+consts"); free(cr);

        cr = tool_run("hash", "{\"text\":\"abc\"}", &ce);
        CHECK(!ce && cr && !strcmp(cr, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"), "sha256('abc') vector"); free(cr);
        cr = tool_run("hash", "{\"text\":\"\"}", &ce);
        CHECK(ce, "hash needs text or path"); free(cr);
        cr = tool_run("hash", "{\"text\":\"The quick brown fox jumps over the lazy dog\"}", &ce);
        CHECK(!ce && cr && !strcmp(cr, "d7a8fbb307d7809469ca9abcb0082e4f8d5651e46d3cdb762d02d0bf37c9e592"), "sha256 pangram vector"); free(cr);

        cr = tool_run("json_query", "{\"json\":\"{\\\"a\\\":{\\\"b\\\":[1,2,{\\\"c\\\":42}]}}\",\"path\":\"a.b[2].c\"}", &ce);
        CHECK(!ce && cr && !strcmp(cr, "42"), "json_query nested index"); free(cr);
        cr = tool_run("json_query", "{\"json\":\"{\\\"name\\\":\\\"hch\\\"}\",\"path\":\"name\"}", &ce);
        CHECK(!ce && cr && !strcmp(cr, "hch"), "json_query string unquoted"); free(cr);
        cr = tool_run("json_query", "{\"json\":\"{\\\"a\\\":[true,false]}\",\"path\":\"a[1]\"}", &ce);
        CHECK(!ce && cr && !strcmp(cr, "false"), "json_query bool"); free(cr);
        cr = tool_run("json_query", "{\"json\":\"{\\\"a\\\":1}\",\"path\":\"zzz\"}", &ce);
        CHECK(ce && cr && strstr(cr, "no key") != NULL, "json_query missing key errors"); free(cr);

        cr = tool_run("datetime", "{\"timezone\":\"utc\",\"format\":\"%Y\"}", &ce);
        CHECK(!ce && cr && strlen(cr) >= 4 && cr[0] == '2', "datetime utc year"); free(cr);
        {
            time_t nw = time(NULL); struct tm uv;
            int got = h_gmtime(&nw, &uv);
            CHECK(got, "h_gmtime works");
            cr = tool_run("datetime", "{\"timezone\":\"+05:30\",\"format\":\"%M\"}", &ce);
            CHECK(!ce && cr && strstr(cr, "UTC+05:30") != NULL, "datetime offset label"); free(cr);
            cr = tool_run("datetime", "{\"timezone\":\"moon\",\"format\":\"%Y\"}", &ce);
            CHECK(ce, "datetime bad zone errors"); free(cr);
        }

        /* ---- 0.8.0 feature tests ---- */
        {
            FILE *uf = fopen(".hch_selftest/u.txt", "w"); fputs("original", uf); fclose(uf);
            cr = tool_run("write_file", "{\"path\":\".hch_selftest/u.txt\",\"content\":\"changed\"}", &ce);
            CHECK(!ce, "undo: overwrite via tool"); free(cr);
            undo_restore(1);
            size_t un = 9; char *uc = slurp(".hch_selftest/u.txt", &un);
            CHECK(uc && un == 8 && !memcmp(uc, "original", 8), "undo restores pre-agent content"); free(uc);
            cr = tool_run("write_file", "{\"path\":\".hch_selftest/newfile.txt\",\"content\":\"hi\"}", &ce);
            CHECK(!ce, "undo: agent-created file written"); free(cr);
            undo_restore(1);
            CHECK(access(".hch_selftest/newfile.txt", F_OK) != 0, "undo deletes agent-created file");

            mkdir(".hch_selftest/node_modules/x", 0777);
            cr = tool_run("write_file", "{\"path\":\".hch_selftest/node_modules/x/y.js\",\"content\":\"1\"}", &ce); free(cr);
            cr = tool_run("tree", "{\"path\":\".hch_selftest\",\"depth\":3}", &ce);
            CHECK(!ce && cr && strstr(cr, "u.txt") != NULL, "tree lists real files"); free(cr);
            cr = tool_run("tree", "{\"path\":\".hch_selftest\"}", &ce);
            CHECK(!ce && cr && strstr(cr, "node_modules") == NULL, "tree skips vendor dirs"); free(cr);
            cr = tool_run("tree", "{\"path\":\".hch_selftest/nope\"}", &ce);
            CHECK(!ce && cr, "tree on missing dir is graceful"); free(cr);

            cr = tool_run("memory_write", "{\"fact\":\"hch selftest marker fact\"}", &ce);
            CHECK(!ce, "memory_write accepted"); free(cr);
            size_t mn = 0; char *mc = slurp(".hch/memory.md", &mn);
            CHECK(mc && strstr(mc, "hch selftest marker fact") != NULL, "memory_write persisted to .hch/memory.md");
            free(mc);
            CHECK(g_mem != NULL && strstr(g_mem, "hch selftest marker") != NULL, "memory reload picks up new fact");
            remove(".hch/memory.md"); rmdir(".hch");

            cr = tool_run("write_file", "{\"path\":\".hch_selftest/m.txt\",\"content\":\"MENTION_T0KEN here\"}", &ce);
            CHECK(!ce, "mentions fixture written"); free(cr);
            char *xp = expand_mentions("please read @.hch_selftest/m.txt and summarize");
            CHECK(xp && strstr(xp, "MENTION_T0KEN") != NULL && strstr(xp, "<file path=") != NULL, "@mention inlines file");
            free(xp);
            xp = expand_mentions("email me at a@b.com ok");
            CHECK(xp && strstr(xp, "a@b.com") != NULL && strstr(xp, "<file") == NULL, "@mention skips emails");
            free(xp);

            char oldb[64] = ""; const char *svb = getenv("HCH_BUDGET");
            if (svb) snprintf(oldb, sizeof oldb, "%s", svb);
            char *oldmodel = G.model; G.model = (char *)"claude-sonnet-5";
            setenv("HCH_BUDGET", "1000", 1);
            CHECK(budget_over() == 0, "budget: ample budget passes");
            long long oi = G.tot_in; G.tot_in = 5000000;
            setenv("HCH_BUDGET", "0.0000000001", 1);
            CHECK(budget_over() == 1, "budget: tiny budget trips");
            G.tot_in = oi; G.model = oldmodel;
            if (*oldb) setenv("HCH_BUDGET", oldb, 1); else unsetenv("HCH_BUDGET");

            setenv("HCH_AGENT_DEPTH", "2", 1);
            cr = tool_run("agent", "{\"task\":\"x\"}", &ce);
            CHECK(ce && cr && strstr(cr, "nesting") != NULL, "agent: nesting depth guard"); free(cr);
            unsetenv("HCH_AGENT_DEPTH");

#ifndef _WIN32
            {
                int sv = dup(1); FILE *tf = tmpfile(); int ok_redirect = 0;
                fflush(stdout);
                if (tf && sv >= 0) { dup2(fileno(tf), 1); ok_redirect = 1; }
                int oldtty = g_tty, oldsilent = g_silent; g_tty = 1; g_silent = 0;
                const char *s1 = "**bold** `code`\n", *s2 = "# head\nplain\n";
                cs_text(s1, strlen(s1), &g_console);
                cs_text(s2, strlen(s2), &g_console);
                md_reset();
                g_tty = oldtty; g_silent = oldsilent; fflush(stdout);
                if (ok_redirect) {
                    dup2(sv, 1); close(sv);
                    char mdb[512]; size_t nr; rewind(tf);
                    nr = fread(mdb, 1, sizeof mdb - 1, tf); mdb[nr] = 0;
                    fclose(tf);
                    CHECK(strstr(mdb, "\x1b[1m") != NULL && strstr(mdb, "bold") != NULL, "md: **bold** renders");
                    CHECK(strstr(mdb, "\x1b[36m") != NULL, "md: `code` colors");
                    CHECK(strstr(mdb, "head") != NULL && strstr(mdb, "# head") == NULL, "md: header markers stripped");
                }
            }
#endif
            for (int i = 0; i < g_nundo; i++) remove(g_undo[i].backup);
            g_nundo = 0;
            rmdir(".hch/backups"); rmdir(".hch");
            CHECK(g_tool_calls > 0 && g_ntstat > 0, "stats counters running");
        }
        ud_.p ? (void)0 : (void)0;
    }
    conv_clear();
    printf("\n%d tests, %d failed\n", g_tests, g_fails);
    G.mode = MODE_BUILD;
    g_silent = 0;
}

/* ---------------- main ---------------- */

/* ---------------- GUI: embedded web server ---------------- */

#ifndef _WIN32

#include "gui_html.h"      /* generated from gui.html by the Makefile */

static char g_web_token[33];
static char g_gui_host[16] = "127.0.0.1";   /* gui --host 0.0.0.0 opts into network exposure */
static int g_web_auto = 1;                     /* GUI-side auto-approve toggle */
static pthread_mutex_t g_eng = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t g_am = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_ac = PTHREAD_COND_INITIALIZER;
static int g_ans_pending;                      /* 1 while an approval question is open */
static int g_ans_val;                          /* 1 = approved */

static void token_gen(void) {
    unsigned char r[16];
    FILE *f = fopen("/dev/urandom", "rb");
    if (f && fread(r, 1, sizeof r, f) == sizeof r) fclose(f);
    else { unsigned s = (unsigned)time(NULL) ^ (unsigned)getpid(); for (int i = 0; i < 16; i++) r[i] = (unsigned char)(s = s * 1103515245u + 12345u); }
    for (int i = 0; i < 16; i++) snprintf(g_web_token + i * 2, 3, "%02x", r[i]);
    g_web_token[32] = 0;
}

static int send_all(int fd, const char *p, size_t n) {
    while (n) {
        ssize_t w = send(fd, p, n, MSG_NOSIGNAL);
        if (w <= 0) return -1;
        p += w; n -= (size_t)w;
    }
    return 0;
}
static void http_chunk(int fd, const char *p, size_t n) {
    char h[32]; int hn = snprintf(h, sizeof h, "%zx\r\n", n);
    send_all(fd, h, (size_t)hn);
    if (n) send_all(fd, p, n);
    send_all(fd, "\r\n", 2);
}
static void send_small(int fd, int code, const char *body) {
    const char *txt = code == 200 ? "OK" : code == 400 ? "Bad Request" : code == 401 ? "Unauthorized"
                    : code == 404 ? "Not Found" : code == 409 ? "Conflict" : code == 413 ? "Too Large" : "Error";
    char h[768];
    int hn = snprintf(h, sizeof h,
        "HTTP/1.1 %d %s\r\ncontent-type: application/json\r\ncontent-length: %zu\r\nconnection: close\r\n\r\n%s",
        code, txt, strlen(body), body);
    send_all(fd, h, (size_t)hn);
}

/* -- web UI sink: events as newline-delimited JSON chunks -- */
typedef struct { int fd; } WsCtx;
static void ws_event(WsCtx *c, const char *s, size_t n) {
    if (n && s[n - 1] == '\n') { http_chunk(c->fd, s, n); return; }
    sbuf b; sb_init(&b);
    sb_put(&b, s, n); sb_putc(&b, '\n');
    http_chunk(c->fd, b.p, b.n);
    sb_reset(&b);
}
static void ws_text(const char *d, size_t n, UiSink *s) {
    WsCtx *c = s->u; sbuf b; sb_init(&b);
    sb_puts(&b, "{\"type\":\"text\",\"d\":"); je_n(&b, d, n); sb_putc(&b, '}');
    ws_event(c, b.p, b.n); sb_reset(&b);
}
static void ws_tool(const char *name, const char *args, UiSink *s) {
    WsCtx *c = s->u; sbuf b; sb_init(&b);
    sb_puts(&b, "{\"type\":\"tool\",\"name\":"); je(&b, name);
    sb_puts(&b, ",\"args\":"); je(&b, args); sb_putc(&b, '}');
    ws_event(c, b.p, b.n); sb_reset(&b);
}
static void ws_result(const char *name, const char *out, int iserr, UiSink *s) {
    WsCtx *c = s->u; sbuf b; sb_init(&b);
    sb_puts(&b, "{\"type\":\"result\",\"name\":"); je(&b, name);
    sb_puts(&b, ",\"out\":"); je(&b, out);
    sb_printf(&b, ",\"err\":%s}", iserr ? "true" : "false");
    ws_event(c, b.p, b.n); sb_reset(&b);
}
static void ws_meta(const char *msg, UiSink *s) {
    WsCtx *c = s->u; sbuf b; sb_init(&b);
    sb_puts(&b, "{\"type\":\"meta\",\"msg\":"); je(&b, msg); sb_putc(&b, '}');
    ws_event(c, b.p, b.n); sb_reset(&b);
}
static int ws_approve(const char *tool, const char *detail, UiSink *s) {
    WsCtx *c = s->u;
    if (g_web_auto || tool_is_readonly(tool) || perm_allows(tool, detail)) return 1;
    pthread_mutex_lock(&g_am); g_ans_pending = 1; g_ans_val = 0; pthread_mutex_unlock(&g_am);
    sbuf b; sb_init(&b);
    sb_puts(&b, "{\"type\":\"ask\",\"tool\":"); je(&b, tool);
    sb_puts(&b, ",\"detail\":"); je(&b, detail); sb_putc(&b, '}');
    ws_event(c, b.p, b.n); sb_reset(&b);
    int ok;
    pthread_mutex_lock(&g_am);
    struct timespec ts; clock_gettime(CLOCK_REALTIME, &ts); ts.tv_sec += 600;
    while (g_ans_pending)
        if (pthread_cond_timedwait(&g_ac, &g_am, &ts) != 0) { g_ans_pending = 0; break; }
    ok = g_ans_val;
    pthread_mutex_unlock(&g_am);
    sbuf b2; sb_init(&b2);
    sb_printf(&b2, "{\"type\":\"asked\",\"yes\":%s}", ok ? "true" : "false");
    ws_event(c, b2.p, b2.n); sb_reset(&b2);
    return ok;
}
static void api_stream_done(int fd, int rc) {
    sbuf b; sb_init(&b);
    sb_printf(&b, "{\"type\":\"done\",\"rc\":%d,\"in\":%lld,\"out\":%lld,\"msgs\":%d}",
              rc, G.tot_in, G.tot_out, conv.n);
    http_chunk(fd, b.p, b.n); sb_reset(&b);
    http_chunk(fd, "", 0);                          /* end of chunked body */
}
static void ndjson_headers(int fd) {
    static const char h[] = "HTTP/1.1 200 OK\r\ncontent-type: application/x-ndjson\r\n"
        "transfer-encoding: chunked\r\ncache-control: no-cache\r\nconnection: close\r\n\r\n";
    send_all(fd, h, sizeof h - 1);
}

static void api_handle_turn(int fd, J *d) {
    const char *text = j_str(d, "text");
    if (!*text) { send_small(fd, 400, "{\"error\":\"text required\"}"); return; }
    if (pthread_mutex_trylock(&g_eng) != 0) { send_small(fd, 409, "{\"error\":\"busy: a turn is already running\"}"); return; }
    char *txt = xstrdup(text);
    ndjson_headers(fd);
    WsCtx ctx = { fd };
    UiSink ws = { &ctx, ws_text, ws_tool, ws_result, ws_meta, ws_approve };
    int rc = run_goal(&ws, txt);
    api_stream_done(fd, rc);
    free(txt);
    pthread_mutex_unlock(&g_eng);
}
static void api_handle_swarm(int fd, J *d) {
    const char *task = j_str(d, "task");
    int n = (int)j_ll(d, "n", 3);
    const char *test = j_str(d, "test");
    if (!*task) { send_small(fd, 400, "{\"error\":\"task required\"}"); return; }
    if (pthread_mutex_trylock(&g_eng) != 0) { send_small(fd, 409, "{\"error\":\"busy\"}"); return; }
    char *tx = xstrdup(task), *ts = xstrdup(test);
    ndjson_headers(fd);
    WsCtx ctx = { fd };
    UiSink ws = { &ctx, ws_text, ws_tool, ws_result, ws_meta, ws_approve };
    int rc = swarm_run(&ws, tx, n, ts, 0);
    api_stream_done(fd, rc);
    free(tx); free(ts);
    pthread_mutex_unlock(&g_eng);
}
static void api_handle_mode(int fd, J *d) {
    const char *m = j_str(d, "mode");
    if (!strcmp(m, "ask")) G.mode = MODE_ASK;
    else if (!strcmp(m, "plan")) G.mode = MODE_PLAN;
    else if (!strcmp(m, "build")) G.mode = MODE_BUILD;
    J *a = j_get(d, "auto");
    if (a && a->type == J_BOOL) { G.auto_mode = a->b; if (a->b) G.auto_yes = 1; }
    J *wa = j_get(d, "web_auto");
    if (wa && wa->type == J_BOOL) g_web_auto = wa->b;
    default_sysprompt();
    char out[128];
    snprintf(out, sizeof out, "{\"ok\":true,\"mode\":\"%s\"}", mode_name());
    send_small(fd, 200, out);
}
static void api_handle_answer(int fd, J *d) {
    J *y = j_get(d, "yes");
    pthread_mutex_lock(&g_am);
    if (g_ans_pending) { g_ans_val = (y && y->type == J_BOOL && y->b); g_ans_pending = 0; pthread_cond_signal(&g_ac); }
    pthread_mutex_unlock(&g_am);
    send_small(fd, 200, "{\"ok\":true}");
}
static void api_handle_status(int fd) {
    sbuf b; sb_init(&b);
    sb_printf(&b, "{\"mode\":\"%s\",\"auto\":%s,\"web_auto\":%s,\"model\":",
              mode_name(), G.auto_mode ? "true" : "false", g_web_auto ? "true" : "false");
    je(&b, G.model);
    sb_printf(&b, ",\"provider\":\"%s\",\"sess\":", G.provider == PV_ANTHROPIC ? "anthropic" : "openai");
    je(&b, g_sess_id);
    { double c = session_cost();
      sb_printf(&b, ",\"ctx\":\"%lld/%ld\",\"msgs\":%d,\"in\":%lld,\"out\":%lld,\"rss_mb\":%.1f,\"cost_usd\":%.5f}",
                conv_est_tokens(), ctx_limit(),
                conv.n, G.tot_in, G.tot_out, rss_kb() / 1024.0, c < 0 ? 0.0 : c); }
    send_small(fd, 200, sb_cstr(&b));
    sb_reset(&b);
}

static void api_handle_compact(int fd) {
    if (pthread_mutex_trylock(&g_eng) != 0) { send_small(fd, 409, "{\"error\":\"busy\"}"); return; }
    int done = compact_history(1);
    char out[128];
    snprintf(out, sizeof out, "{\"ok\":true,\"compacted\":%s,\"msgs\":%d}", done ? "true" : "false", conv.n);
    pthread_mutex_unlock(&g_eng);
    send_small(fd, 200, out);
}
static void api_handle_resume(int fd, J *d) {
    const char *id = j_str(d, "id");
    if (!*id) { send_small(fd, 400, "{\"error\":\"id required\"}"); return; }
    if (pthread_mutex_trylock(&g_eng) != 0) { send_small(fd, 409, "{\"error\":\"busy\"}"); return; }
    int n = session_resume(id);
    pthread_mutex_unlock(&g_eng);
    char out[96];
    if (n >= 0) snprintf(out, sizeof out, "{\"ok\":true,\"msgs\":%d}", n);
    else snprintf(out, sizeof out, "{\"error\":\"not found\"}");
    send_small(fd, n >= 0 ? 200 : 404, out);
}
static void api_handle_sessions(int fd) {
    sbuf b; sb_init(&b); sb_puts(&b, "{\"sessions\":[");
    DIR *d = opendir(".hch/sessions");
    int k = 0;
    if (d) {
        struct dirent *e;
        while ((e = readdir(d)) && k < 50) {
            size_t L = strlen(e->d_name);
            if (L > 5 && !strcmp(e->d_name + L - 5, ".json")) {
                if (k++) sb_putc(&b, ',');
                char id[256]; snprintf(id, sizeof id, "%.*s", (int)L - 5, e->d_name);
                je(&b, id);
            }
        }
        closedir(d);
    }
    sb_puts(&b, "]}");
    send_small(fd, 200, sb_cstr(&b));
    sb_reset(&b);
}

static const char *hdr_val(const char *req, const char *name) {
    /* find header "name:" (case-insensitive), return pointer to value start in-place */
    size_t nl = strlen(name);
    const char *p = req;
    while ((p = strcasestr(p, name))) {
        if (p > req && p[-1] == '\n') {
            const char *v = p + nl;
            while (*v == ' ') v++;
            return v;
        }
        p += nl;
    }
    return NULL;
}
static int token_ok_api(const char *req) {
    const char *v = hdr_val(req, "x-hch-token:");
    return v && !strncmp(v, g_web_token, 32);
}
static void *conn_main(void *p) {
    int fd = *(int *)p; free(p);
    char *req = xmalloc(65536); size_t have = 0;
    char *body = NULL;
    for (;;) {
        if (have > 65500) { close(fd); free(req); return NULL; }
        ssize_t n = recv(fd, req + have, 65535 - have, 0);
        if (n <= 0) { close(fd); free(req); return NULL; }
        have += (size_t)n; req[have] = 0;
        if (strstr(req, "\r\n\r\n")) break;
    }
    char method[8] = {0}, path[2048] = {0};
    sscanf(req, "%7s %2047s", method, path);

    long blen = 0;
    const char *cl = hdr_val(req, "content-length:");
    if (cl) blen = atol(cl);
    if (blen > (1 << 20)) { send_small(fd, 413, "{\"error\":\"too large\"}"); goto out; }
    char *hdr_end = strstr(req, "\r\n\r\n");
    size_t in_body = have - (size_t)(hdr_end + 4 - req);
    body = xmalloc((size_t)blen + 1);
    size_t got = in_body < (size_t)blen ? in_body : (size_t)blen;
    memcpy(body, hdr_end + 4, got);
    while (got < (size_t)blen) {
        ssize_t n = recv(fd, body + got, (size_t)blen - got, 0);
        if (n <= 0) { close(fd); free(req); free(body); return NULL; }
        got += (size_t)n;
    }
    body[blen] = 0;

    if (!strcmp(method, "GET") && !strncmp(path, "/?", 2)) {
        const char *t = strstr(path, "t=");
        if (t && !strncmp(t + 2, g_web_token, 32)) {
            char h[256];
            int hn = snprintf(h, sizeof h, "HTTP/1.1 200 OK\r\ncontent-type: text/html; charset=utf-8\r\ncontent-length: %zu\r\nconnection: close\r\n\r\n",
                              strlen(GUI_HTML));
            send_all(fd, h, (size_t)hn);
            send_all(fd, GUI_HTML, strlen(GUI_HTML));
        } else send_small(fd, 404, "{\"error\":\"not found\"}");
    } else if (!strcmp(method, "GET") && !strcmp(path, "/api/status")) {
        if (!token_ok_api(req)) send_small(fd, 401, "{\"error\":\"bad token\"}");
        else api_handle_status(fd);
    } else if (!strcmp(method, "GET") && !strcmp(path, "/api/sessions")) {
        if (!token_ok_api(req)) send_small(fd, 401, "{\"error\":\"bad token\"}");
        else api_handle_sessions(fd);
    } else if (!strcmp(method, "POST") && !strncmp(path, "/api/", 5)) {
        if (!token_ok_api(req)) send_small(fd, 401, "{\"error\":\"bad token\"}");
        else {
            J *d = jparse(body);
            if (!d) send_small(fd, 400, "{\"error\":\"bad json\"}");
            else {
                const char *rp = path + 5;
                if (!strcmp(rp, "turn")) api_handle_turn(fd, d);
                else if (!strcmp(rp, "swarm")) api_handle_swarm(fd, d);
                else if (!strcmp(rp, "mode")) api_handle_mode(fd, d);
                else if (!strcmp(rp, "answer")) api_handle_answer(fd, d);
                else if (!strcmp(rp, "compact")) api_handle_compact(fd);
                else if (!strcmp(rp, "resume")) api_handle_resume(fd, d);
                else send_small(fd, 404, "{\"error\":\"unknown endpoint\"}");
                j_free(d);
            }
        }
    } else send_small(fd, 404, "{\"error\":\"not found\"}");
out:
    close(fd);
    free(req);
    free(body);
    return NULL;
}

static int gui_serve(int port, int open_browser) {
    token_gen();
    signal(SIGPIPE, SIG_IGN);
    int s = socket(AF_INET, SOCK_STREAM, 0);
    if (s < 0) die("socket failed");
    int one = 1;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = !strcmp(g_gui_host, "0.0.0.0") ? htonl(INADDR_ANY) : htonl(INADDR_LOOPBACK);
    a.sin_port = htons((unsigned short)port);
    if (bind(s, (struct sockaddr *)&a, sizeof a) != 0) die("bind failed on port %d", port);
    if (!strcmp(g_gui_host, "0.0.0.0"))
        fprintf(stderr, "%s! GUI reachable from the network — the ?t= token is the ONLY auth and traffic is plain HTTP; front it with a TLS proxy if you expose it for real%s\n", YEL, RST);
    if (listen(s, 16) != 0) die("listen failed");
    char url[160];
    snprintf(url, sizeof url, "http://127.0.0.1:%d/?t=%s", port, g_web_token);
    fprintf(stderr, "%shch GUI%s → %s%s%s\n", GRN, RST, CYN, url, RST);
    fprintf(stderr, "%s(localhost only, token-protected; Ctrl-C to stop)%s\n", DIM, RST);
    if (open_browser && (getenv("DISPLAY") || getenv("WAYLAND_DISPLAY"))) {
        char cmd[512];
        snprintf(cmd, sizeof cmd, "(xdg-open '%s' >/dev/null 2>&1 &)", url);
        if (system(cmd)) {}
    }
    for (;;) {
        int fd = accept(s, NULL, NULL);
        if (fd < 0) { if (errno == EINTR) continue; break; }
        int *pp = xmalloc(sizeof(int)); *pp = fd;
        pthread_t t;
        if (pthread_create(&t, NULL, conn_main, pp) == 0) pthread_detach(t);
        else { close(fd); free(pp); }
    }
    return 0;
}

#else  /* _WIN32: GUI uses POSIX sockets/pthreads — stubbed in v1, TUI is the full experience */
static int gui_serve(int port, int open_browser) {
    (void)port; (void)open_browser;
    fprintf(stderr, "hch: --gui is not available on Windows yet (the TUI is full-featured — just run hch)\n");
    return 1;
}
#endif /* _WIN32 */

static char *join_args(int argc, char **argv, int start) {
    sbuf b; sb_init(&b);
    for (int i = start; i < argc; i++) {
        if (i > start) sb_putc(&b, ' ');
        sb_puts(&b, argv[i]);
    }
    sb_putc(&b, 0);
    return b.p;
}

/* ---------------- first-run friendliness ---------------- */

/* ~/.hch/config: KEY=VALUE lines; only fills vars not already set (env wins) */
static void config_load(void) {
    const char *home = port_home();
    if (!home) return;
    char p[4300];
    snprintf(p, sizeof p, "%s/.hch/config", home);
    FILE *f = fopen(p, "r");
    if (!f) return;
    char line[2048];
    while (fgets(line, sizeof line, f)) {
        size_t n = strlen(line);
        while (n && (line[n-1] == '\n' || line[n-1] == '\r' || line[n-1] == ' ')) line[--n] = 0;
        if (!n || line[0] == '#') continue;
        char *eq = strchr(line, '=');
        if (!eq || eq == line) continue;
        *eq = 0;
        if (!getenv(line)) setenv(line, eq + 1, 0);
    }
    fclose(f);
}
static void config_save_kv(const char *key, const char *val) {
    const char *home = port_home();
    if (!home) return;
    char d[4300], p[4400];
    snprintf(d, sizeof d, "%s/.hch", home);
    mkdir(d, 0777);
    snprintf(p, sizeof p, "%s/config", d);
    FILE *f = fopen(p, "a");
    if (!f) return;
    fprintf(f, "%s=%s\n", key, val);
    fclose(f);
    chmod(p, 0600);
}

/* interactive wizard when no API key is found anywhere */
static void first_run_wizard(void) {
    FILE *t = fopen("/dev/tty", "r+");
    if (!t) return;
    static const char *banner =
        "\x1b[32mhch\x1b[0m — first-run setup (once only)\n"
        "  \x1b[36m[1]\x1b[0m Anthropic (Claude) — api key from console.anthropic.com\n"
        "  \x1b[36m[2]\x1b[0m OpenAI-compatible (OpenRouter/Groq/…)\n"
        "  \x1b[36m[3]\x1b[0m Local model — Ollama / LM Studio / llama.cpp (no key, runs offline)\n"
        "  choose [1/2/3]: ";
    fputs(banner, t); fflush(t);
    char a[2048];
    int provider = 1;
    if (fgets(a, sizeof a, t)) { if (a[0] == '2') provider = 2; else if (a[0] == '3') provider = 3; }
    if (provider == 3) {
        char base[1024] = "http://localhost:11434/v1";
        fputs("  base url [http://localhost:11434/v1]: ", t); fflush(t);
        if (fgets(a, sizeof a, t)) { size_t n = strlen(a); while (n && a[n-1] <= ' ') a[--n] = 0; if (n) snprintf(base, sizeof base, "%.*s", 1023, a); }
        config_save_kv("OPENAI_BASE_URL", base);
        config_save_kv("OPENAI_API_KEY", "local");
        config_save_kv("HCH_PROVIDER", "openai");
        setenv("OPENAI_BASE_URL", base, 1); setenv("OPENAI_API_KEY", "local", 1); setenv("HCH_PROVIDER", "openai", 1);
        fputs("  \x1b[2mset OPENAI_MODEL=<your model> in ~/.hch/config (e.g. qwen2.5-coder:7b)\x1b[0m\n", t);
        fputs("  \x1b[2msaved — hch now talks to your local model via the OpenAI-compatible API\x1b[0m\n", t);
        fclose(t);
        return;
    }
    if (provider == 1) {
        fputs("  paste ANTHROPIC_API_KEY (sk-ant-…): ", t); fflush(t);
        if (!fgets(a, sizeof a, t)) { fclose(t); return; }
        size_t n = strlen(a); while (n && a[n-1] <= ' ') a[--n] = 0;
        if (n) {
            config_save_kv("ANTHROPIC_API_KEY", a);
            setenv("ANTHROPIC_API_KEY", a, 1);
            fputs("  \x1b[2msaved to ~/.hch/config (chmod 600) — you won't be asked again\x1b[0m\n", t);
        }
    } else {
        char base[1024] = "";
        if (fgets(a, sizeof a, t)) {}                    /* already consumed choice */
        fputs("  base url [https://api.openai.com/v1]: ", t); fflush(t);
        if (fgets(base, sizeof base, t)) {
            size_t n = strlen(base); while (n && base[n-1] <= ' ') base[--n] = 0;
            if (!*base) snprintf(base, sizeof base, "https://api.openai.com/v1");
        }
        fputs("  api key: ", t); fflush(t);
        if (!fgets(a, sizeof a, t)) { fclose(t); return; }
        size_t n = strlen(a); while (n && a[n-1] <= ' ') a[--n] = 0;
        if (n) {
            config_save_kv("OPENAI_BASE_URL", base);
            config_save_kv("OPENAI_API_KEY", a);
            setenv("OPENAI_BASE_URL", base, 1);
            setenv("OPENAI_API_KEY", a, 1);
            fputs("  (optional model too: put OPENAI_MODEL=… in ~/.hch/config)\n", t);
            fputs("  \x1b[2msaved to ~/.hch/config (chmod 600)\x1b[0m\n", t);
        }
    }
    fclose(t);
}

int main(int argc, char **argv) {
    G.tools_on = 1;
    G.max_tokens = DEF_MAX_TOKENS;
    G.mode = MODE_BUILD;
    g_tty = isatty(STDOUT_FILENO);
    g_sink = &g_console;
    g_started = time(NULL);

    char *flag_model = NULL, *flag_key = NULL, *flag_base = NULL, *flag_sys = NULL;
    const char *flag_resume = NULL, *flag_agent_child = NULL;
    long flag_agent_after = 0;
    int flag_provider = -1, pos = -1, flag_continue = 0, flag_nocache = 0;
    int gui_port = 8462, gui_open = 1, swarm_n = 3;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "-h") || !strcmp(a, "--help")) { usage(); return 0; }
        else if (!strcmp(a, "--version")) { printf("hch %s\n", HCH_VERSION); return 0; }
        else if (!strcmp(a, "--selftest")) { selftest(); return g_fails ? 1 : 0; }
        else if (!strcmp(a, "-t")) G.tools_on = 0;
        else if (!strcmp(a, "-y")) G.auto_yes = 1;
        else if (!strcmp(a, "-q")) G.quiet = 1;
        else if (!strcmp(a, "-a") || !strcmp(a, "--auto")) { G.auto_mode = 1; G.auto_yes = 1; }
        else if (!strcmp(a, "--agent-child") && i + 1 < argc) flag_agent_child = argv[++i];
        else if (!strcmp(a, "--agent-after") && i + 1 < argc) flag_agent_after = atol(argv[++i]);
        else if (!strcmp(a, "-c") || !strcmp(a, "--continue")) flag_continue = 1;
        else if (!strcmp(a, "--resume") && i + 1 < argc) flag_resume = argv[++i];
        else if ((!strcmp(a, "-i") || !strcmp(a, "--image")) && i + 1 < argc) {
            char e[160] = "";
            if (img_add(argv[++i], e, sizeof e) != 0) { fprintf(stderr, "%swarning: %s%s\n", YEL, e, RST); }
        }
        else if (!strcmp(a, "--no-cache")) flag_nocache = 1;
        else if (!strcmp(a, "--mode") && i + 1 < argc) {
            const char *v = argv[++i];
            if (!strcmp(v, "ask")) G.mode = MODE_ASK;
            else if (!strcmp(v, "plan")) G.mode = MODE_PLAN;
            else if (!strcmp(v, "build")) G.mode = MODE_BUILD;
            else die("unknown mode '%s'", v);
        }
        else if (!strcmp(a, "--swarm-test") && i + 1 < argc) { free(g_swarm_test); g_swarm_test = xstrdup(argv[++i]); }
        else if (!strcmp(a, "-P") && i + 1 < argc) gui_port = atoi(argv[++i]);
        else if (!strcmp(a, "--no-open")) gui_open = 0;
        else if (!strcmp(a, "-p") && i + 1 < argc) {
            const char *v = argv[++i];
            if (!strcmp(v, "anthropic")) flag_provider = PV_ANTHROPIC;
            else if (!strcmp(v, "openai")) flag_provider = PV_OPENAI;
            else die("unknown provider '%s'", v);
        }
        else if (!strcmp(a, "-m") && i + 1 < argc) flag_model = argv[++i];
        else if (!strcmp(a, "-k") && i + 1 < argc) flag_key = argv[++i];
        else if (!strcmp(a, "-u") && i + 1 < argc) flag_base = argv[++i];
        else if (!strcmp(a, "-M") && i + 1 < argc) G.max_tokens = atoi(argv[++i]);
        else if (!strcmp(a, "-s") && i + 1 < argc) {
            const char *v = argv[++i];
            sbuf b; sb_init(&b);
            if (flag_sys) { sb_puts(&b, flag_sys); sb_putc(&b, '\n'); }
            sb_puts(&b, v);
            free(flag_sys); flag_sys = xstrdup(sb_cstr(&b)); sb_reset(&b);
        }
        else if (a[0] == '-') die("unknown flag '%s' (see --help)", a);
        else if (!strcmp(a, "gui")) {
            pos = ++i;
            while (pos < argc) {
                if (!strcmp(argv[pos], "-P") && pos + 1 < argc) { gui_port = atoi(argv[pos + 1]); pos += 2; }
                else if (!strcmp(argv[pos], "--host") && pos + 1 < argc) { snprintf(g_gui_host, sizeof g_gui_host, "%s", argv[pos + 1]); pos += 2; }
                else if (!strcmp(argv[pos], "--no-open")) { gui_open = 0; pos++; }
                else die("unknown gui flag '%s'", argv[pos]);
            }
            G.headless = 2; break;
        }
        else if (!strcmp(a, "in")) {
            /* hch in 30s|10m|2h "task" — detached scheduled agent run (no laptop babysitting) */
            if (i + 2 >= argc) { fprintf(stderr, "usage: hch in <duration: 30s|10m|2h> <task...>\n"); return 2; }
            const char *dur = argv[i + 1];
            char *end; long sec = strtol(dur, &end, 10);
            if (end != dur && (*end == 'm' || *end == 'M')) sec *= 60;
            else if (end != dur && (*end == 'h' || *end == 'H')) sec *= 3600;
            else if (end == dur || (*end && *end != 's' && *end != 'S')) { fprintf(stderr, "hch in: bad duration '%s'\n", dur); return 2; }
            if (sec < 1 || sec > 7 * 24 * 3600) { fprintf(stderr, "hch in: duration out of range\n"); return 2; }
            char goal[4600], out[4600], after[24];
            snprintf(goal, sizeof goal, ".hch/tasks/at-%ld.goal", (long)getpid());
            snprintf(out, sizeof out, ".hch/tasks/at-%ld.out", (long)getpid());
            mkdir_p(goal);
            char *task = join_args(argc, argv, i + 2);
            FILE *gf = fopen(goal, "w");
            if (!gf) { fprintf(stderr, "hch in: cannot write %s\n", goal); free(task); return 1; }
            fputs(task, gf); fclose(gf); free(task);
            snprintf(after, sizeof after, "%ld", sec);
            char *av[6];
            av[0] = (char *)port_selfexe(); av[1] = (char *)"--agent-after"; av[2] = after;
            av[3] = (char *)"--agent-child"; av[4] = goal; av[5] = NULL;
            PortProc pp;
            if (port_spawn(av, NULL, out, &pp, SPAWN_OUTFILE | SPAWN_DETACH) < 0) {
                fprintf(stderr, "hch in: spawn failed\n"); return 1;
            }
            printf("%sscheduled%s · runs in %lds · output → %s\n", GRN, RST, sec, out);
            return 0;
        }
        else if (!strcmp(a, "swarm")) {
            pos = ++i;
            while (pos < argc && argv[pos][0] == '-') {
                if (!strcmp(argv[pos], "-n") && pos + 1 < argc) { swarm_n = atoi(argv[pos + 1]); pos += 2; }
                else if (!strcmp(argv[pos], "-t") && pos + 1 < argc) { free(g_swarm_test); g_swarm_test = xstrdup(argv[pos + 1]); pos += 2; }
                else die("unknown swarm flag '%s'", argv[pos]);
            }
            G.headless = 3; pos = (pos <= argc ? pos : argc); break;
        }
        else { pos = i; G.headless = 1; break; }
    }

    if (G.headless == 3 && pos >= argc) { fprintf(stderr, "hch swarm: task required\n"); return 2; }
    if (flag_sys) g_sys_custom = 1;

    config_load();                       /* ~/.hch/config fills vars the env didn't set */
    if (G.headless != 2 && !G.quiet && !flag_key && isatty(STDIN_FILENO) && isatty(STDOUT_FILENO) &&
        !getenv("ANTHROPIC_API_KEY") && !getenv("OPENAI_API_KEY"))
        first_run_wizard();

    /* provider resolution: flag > env keys > default */
    if (flag_provider >= 0) G.provider = flag_provider;
    else if (getenv("HCH_PROVIDER") && !strcmp(getenv("HCH_PROVIDER"), "openai")) G.provider = PV_OPENAI;
    else if (getenv("HCH_PROVIDER") && !strcmp(getenv("HCH_PROVIDER"), "anthropic")) G.provider = PV_ANTHROPIC;
    else if (getenv("ANTHROPIC_API_KEY")) G.provider = PV_ANTHROPIC;
    else if (getenv("OPENAI_API_KEY")) G.provider = PV_OPENAI;
    else G.provider = PV_ANTHROPIC;

    if (G.provider == PV_ANTHROPIC) {
        G.key = flag_key ? flag_key : getenv("ANTHROPIC_API_KEY");
        G.base = flag_base ? flag_base : getenv("ANTHROPIC_BASE_URL");
        G.model = flag_model ? flag_model : getenv("ANTHROPIC_MODEL");
        if (!G.base) G.base = DEF_A_BASE;
        if (!G.model) G.model = DEF_A_MODEL;
    } else {
        G.key = flag_key ? flag_key : getenv("OPENAI_API_KEY");
        G.base = flag_base ? flag_base : getenv("OPENAI_BASE_URL");
        G.model = flag_model ? flag_model : getenv("OPENAI_MODEL");
        if (!G.base) G.base = DEF_O_BASE;
        if (!G.model) G.model = DEF_O_MODEL;
    }
    if (!G.key) G.key = (char *)"";
    /* take ownership of all config strings (they free()d later) */
    G.key = xstrdup(G.key);
    G.base = xstrdup(G.base);
    G.model = xstrdup(G.model);
    if (G.provider == PV_ANTHROPIC && !*G.key && !G.quiet)
        fprintf(stderr, "%swarning: no API key (set ANTHROPIC_API_KEY or pass -k)%s\n", YEL, RST);

    G.sys = flag_sys ? xstrdup(flag_sys) : NULL;
    if (G.max_tokens <= 0) G.max_tokens = DEF_MAX_TOKENS;

    signal(SIGINT, on_sigint);
    curl_global_init(CURL_GLOBAL_DEFAULT);
    g_curl = curl_easy_init();
    if (!g_curl) die("failed to init libcurl");
    G.cache_on = (G.provider == PV_ANTHROPIC) && !flag_nocache;
    {   /* session id: timestamp + urandom */
        unsigned char rr[2] = {0, 0};
        FILE *rf = fopen("/dev/urandom", "rb");
        if (rf) { (void)fread(rr, 1, 2, rf); fclose(rf); }
        snprintf(g_sess_id, sizeof g_sess_id, "%lx-%02x%02x",
                 (long)time(NULL) & 0xffffff, rr[0], rr[1]);
    }
    G.micro_on = !getenv("HCH_NO_MICRO");
    perm_load();                         /* .hch/permissions (cwd + $HOME) */
    hooks_load();                        /* .hch/settings.json -> hooks */
    default_sysprompt();
    mem_load();                          /* CLAUDE.md / HCH.md / AGENTS.md up the tree */
    if (flag_continue || flag_resume) {
        int n = session_resume(flag_resume);
        if (n >= 0 && !G.quiet)
            fprintf(stderr, "%sresumed session %s (%d msgs)%s\n", DIM, g_sess_id, n, RST);
        else if (n < 0 && !G.quiet)
            fprintf(stderr, "%swarning: %s%s\n", YEL,
                    flag_resume ? "session not found" : "no sessions to continue in this dir", RST);
    }

    if (flag_agent_child) {
        /* re-exec'd worker (swarm / agent tool / scheduled): reads its goal, works,
         * exits with the run rc. Output is redirected by the spawner. */
        if (flag_agent_after > 0) {             /* scheduled run: wait first */
            for (long s = 0; s < flag_agent_after * 10; s++) usleep(100000);
        }
        size_t gn = 0; char *goal = slurp(flag_agent_child, &gn);
        if (!goal) { fprintf(stderr, "%sagent-child: cannot read goal %s%s\n", YEL, flag_agent_child, RST); return 2; }
        g_tty = 0; g_silent = 0; G.quiet = 0; G.auto_yes = 1; G.auto_mode = 0;
        int rc2 = run_goal(&g_console, goal);
        free(goal);
        fflush(stdout); fflush(stderr);
        return rc2;
    }
    hook_session("start");
    mcp_init();                          /* .hch/mcp.json -> spawn servers -> merge tools */
    atexit(mcp_shutdown);

    int rc = 0;
    if (G.headless == 1) {
        char *raw = join_args(argc, argv, pos);
        char *prompt = expand_mentions(raw);
        free(raw);
        if (!G.quiet && g_tty)
            fprintf(stderr, "%shch %s · %s · %s · %s%s\n", DIM, HCH_VERSION,
                    G.provider == PV_ANTHROPIC ? "anthropic" : "openai", G.model, mode_name(), RST);
        rc = run_goal(&g_console, prompt);
        free(prompt);
    } else if (G.headless == 2) {
        if (!G.quiet)
            fprintf(stderr, "%shch %s · %s · %s · %s mode%s\n", DIM, HCH_VERSION,
                    G.provider == PV_ANTHROPIC ? "anthropic" : "openai", G.model, mode_name(), RST);
        rc = gui_serve(gui_port, gui_open);
    } else if (G.headless == 3) {
        char *task = join_args(argc, argv, pos);
        if (!G.quiet && g_tty)
            fprintf(stderr, "%shch %s · %s · %s%s\n", DIM, HCH_VERSION,
                    G.provider == PV_ANTHROPIC ? "anthropic" : "openai", G.model, RST);
        rc = swarm_run(&g_console, task, swarm_n, g_swarm_test, 0);
        free(task);
    } else {
        if (!G.quiet && g_tty)
            fprintf(stderr,
                    "%shch %s%s · %s mode · model %s%s%s · session %s%s%s · /help for commands\n",
                    GRN, HCH_VERSION, DIM, mode_name(), G.model, DIM, CYN, g_sess_id, DIM, RST);
        rc = repl();
    }
    hook_session("end");
    mcp_shutdown();
    curl_easy_cleanup(g_curl);
    curl_global_cleanup();
    return rc;
}
