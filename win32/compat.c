/* see compat.h — shared helpers for POSIX + shims for _WIN32 */
#ifndef _WIN32
#  define _POSIX_C_SOURCE 200809L
#  define _GNU_SOURCE
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <sys/stat.h>
#ifndef _WIN32
#  include <unistd.h>
#  include <fcntl.h>
#  include <signal.h>
#  include <sys/wait.h>
#  include <poll.h>
#endif
#include "compat.h"

char *h_getline(FILE *f, size_t *len) {
    /* getline(3) semantics with manual growth: KEEPS the trailing '\n' when
     * present (callers strip), *len counts bytes excluding the NUL */
    size_t cap = 512, n = 0;
    char *buf = malloc(cap);
    if (!buf) return NULL;
    int c = EOF;
    while ((c = fgetc(f)) != EOF) {
        if (n + 1 >= cap) { cap *= 2; char *nb = realloc(buf, cap); if (!nb) { free(buf); return NULL; } buf = nb; }
        buf[n++] = (char)c;
        if (c == '\n') break;
    }
    if (n == 0 && c == EOF) { free(buf); return NULL; }
    buf[n] = 0;
    if (len) *len = n;
    return buf;
}

int port_pipe_ready(FILE *f, int ms) {
#ifdef _WIN32
    /* CRT pipe fd -> HANDLE; PeekNamedPipe reports pending bytes (sockets N/A) */
    HANDLE h = (HANDLE)_get_osfhandle(_fileno(f));
    if (h == INVALID_HANDLE_VALUE) { errno = EBADF; return -1; }
    DWORD avail = 0;
    if (!PeekNamedPipe(h, NULL, 0, NULL, &avail, NULL)) return 1;  /* peer closed: read gives EOF */
    if (avail > 0) return 1;
    if (ms > 0) Sleep((DWORD)ms);
    return 0;
#else
    struct pollfd pfd = { fileno(f), POLLIN, 0 };
    return poll(&pfd, 1, ms);
#endif
}

int compat_mkdir_p(const char *path) {
    char tmp[4096];
    size_t L = strlen(path);
    if (L >= sizeof tmp) return -1;
    memcpy(tmp, path, L + 1);
    for (char *p = tmp + 1; ; p++) {
        if (*p == '/' || *p == PATH_SEP || *p == 0) {
            char save = *p; *p = 0;
            mkdir(tmp, 0777);
            if ((*p = save) == 0) break;
        }
    }
    return 0;
}

int port_rename(const char *tmp, const char *dst) {
#ifdef _WIN32
    remove(dst);                       /* MSVCRT rename won't overwrite */
#endif
    return rename(tmp, dst);
}

#ifdef _WIN32
int compat_setenv(const char *name, const char *val, int overwrite) {
    if (!overwrite && getenv(name)) return 0;
    char b[8192];
    snprintf(b, sizeof b, "%s=%s", name, val);
    return _putenv(_strdup(b));   /* note: _putenv keeps pointer; _strdup-owned leak per set — bounded in practice */
}
int compat_unsetenv(const char *name) {
    char b[2048]; snprintf(b, sizeof b, "%s=", name);
    return _putenv(_strdup(b));
}
const char *port_home(void) {
    const char *h = getenv("HOME");
    if (h && *h) return h;
    h = getenv("USERPROFILE");
    if (h && *h) return h;
    return "C:\\";
}
const char *port_shell_flag(void) { return "/c"; }
const char *port_shell(void) {
    const char *cs = getenv("COMSPEC");
    return (cs && *cs) ? cs : "cmd.exe";
}

/* ---------------- _WIN32 spawn ---------------- */

#  ifndef CREATE_NO_WINDOW
#    define CREATE_NO_WINDOW 0x08000000
#  endif
typedef struct { PROCESS_INFORMATION pi; int used; } WinProc;
static WinProc g_wp[32];

static int wp_reg(PROCESS_INFORMATION *pi) {
    for (int i = 0; i < 32; i++)
        if (!g_wp[i].used) { g_wp[i].pi = *pi; g_wp[i].used = 1; return (int)pi->dwProcessId; }
    return -1;
}
static PROCESS_INFORMATION *wp_find(long pid) {
    for (int i = 0; i < 32; i++)
        if (g_wp[i].used && (long)g_wp[i].pi.dwProcessId == pid) return &g_wp[i].pi;
    return NULL;
}

long port_spawn(char *const argv[], const char *cwd, const char *outfile, PortProc *pp, int flags) {
    /* join argv into a cmdline (quote args containing spaces) */
    char cmdl[8192] = ""; size_t n = 0;
    for (int i = 0; argv[i]; i++) {
        int needs = !!strchr(argv[i], ' ');
        n += snprintf(cmdl + n, sizeof cmdl - n, "%s%s%s%s",
                      i ? " " : "", needs ? "\"" : "", argv[i], needs ? "\"" : "");
    }
    if (n >= sizeof cmdl - 1) return -1;

    HANDLE hin = NULL, hout = NULL;
    SECURITY_ATTRIBUTES sa = { sizeof sa, NULL, TRUE };
    int ex[2] = { 0, 0 };
    if ((flags & SPAWN_PIPES) && pp) {
        HANDLE rdIn, wrIn, rdOut, wrOut;
        if (!CreatePipe(&rdIn, &wrIn, &sa, 0) || !CreatePipe(&rdOut, &wrOut, &sa, 0)) return -1;
        SetHandleInformation(wrIn, HANDLE_FLAG_INHERIT, 0);
        SetHandleInformation(rdOut, HANDLE_FLAG_INHERIT, 0);
        hin = rdIn; hout = wrOut;
        ex[0] = _open_osfhandle((intptr_t)wrIn, 0);
        ex[1] = _open_osfhandle((intptr_t)rdOut, _O_RDONLY | _O_TEXT);
    } else if ((flags & SPAWN_OUTFILE) && outfile) {
        hout = CreateFileA(outfile, GENERIC_WRITE, FILE_SHARE_READ, &sa,
                           CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        if (hout == INVALID_HANDLE_VALUE) hout = NULL;
    }

    STARTUPINFOA si; memset(&si, 0, sizeof si); si.cb = sizeof si;
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput  = hin  ? hin  : GetStdHandle(STD_INPUT_HANDLE);
    si.hStdOutput = hout ? hout : GetStdHandle(STD_OUTPUT_HANDLE);
    si.hStdError  = hout ? hout : GetStdHandle(STD_ERROR_HANDLE);
    PROCESS_INFORMATION pi; memset(&pi, 0, sizeof pi);
    DWORD cflags = (flags & SPAWN_DETACH) ? CREATE_NO_WINDOW : 0;
    if (!CreateProcessA(NULL, cmdl, NULL, NULL, TRUE, cflags, NULL, cwd, &si, &pi)) {
        if (hin) CloseHandle(hin);
        if (hout) CloseHandle(hout);
        return -1;
    }
    if (hin) CloseHandle(hin);
    if (hout) CloseHandle(hout);
    CloseHandle(pi.hThread);
    wp_reg(&pi);
    if (pp) {
        pp->pid = (long)pi.dwProcessId; pp->hproc = pi.hProcess;
        pp->in_fd = ex[0]; pp->out_fd = ex[1];
    }
    return (long)pi.dwProcessId;
}
int port_wait(long pid, int block) {
    PROCESS_INFORMATION *pi = wp_find(pid);
    if (!pi) return -1;
    DWORD rc = WaitForSingleObject(pi->hProcess, block ? INFINITE : 0);
    if (rc == WAIT_TIMEOUT) return -1;
    DWORD code = 0; GetExitCodeProcess(pi->hProcess, &code);
    for (int i = 0; i < 32; i++)
        if (g_wp[i].used && (long)g_wp[i].pi.dwProcessId == pid) { CloseHandle(g_wp[i].pi.hProcess); g_wp[i].used = 0; }
    return (int)code;
}
void port_kill(long pid) {
    PROCESS_INFORMATION *pi = wp_find(pid);
    if (pi) TerminateProcess(pi->hProcess, 2);
}
const char *port_selfexe(void) {
    static char buf[4096];
    DWORD n = GetModuleFileNameA(NULL, buf, sizeof buf - 1);
    buf[n < sizeof buf ? n : sizeof buf - 1] = 0;
    return buf;
}

#else /* ---------------- POSIX spawn ---------------- */

long port_spawn(char *const argv[], const char *cwd, const char *outfile, PortProc *pp, int flags) {
    int in_p[2] = { -1, -1 }, out_p[2] = { -1, -1 };
    if ((flags & SPAWN_PIPES) && pp) {
        if (pipe(in_p) || pipe(out_p)) return -1;
    }
    pid_t p = fork();
    if (p == 0) {
        if ((flags & SPAWN_PIPES) && pp) {
            dup2(in_p[0], 0); dup2(out_p[1], 1);
            close(in_p[0]); close(in_p[1]); close(out_p[0]); close(out_p[1]);
        }
        if (flags & SPAWN_DETACH) setsid();
        if ((flags & SPAWN_OUTFILE) && outfile) {
            int fd = open(outfile, O_WRONLY | O_CREAT | O_TRUNC, 0666);
            if (fd >= 0) { dup2(fd, 1); dup2(fd, 2); if (fd > 2) close(fd); }
        }
        if (cwd && *cwd) (void)!chdir(cwd);
        execvp(argv[0], argv);
        _exit(127);
    }
    if ((flags & SPAWN_PIPES) && pp) {
        close(in_p[0]); close(out_p[1]);
        pp->in_fd = in_p[1]; pp->out_fd = out_p[0];
    }
    if (p <= 0) {
        if ((flags & SPAWN_PIPES) && pp) { close(in_p[1]); close(out_p[0]); }
        return -1;
    }
    if (pp) pp->pid = (long)p;
    return (long)p;
}
int port_wait(long pid, int block) {
    int st = 0;
    pid_t r;
    do { r = waitpid((pid_t)pid, &st, block ? 0 : WNOHANG); }
    while (r < 0 && errno == EINTR);
    if (r == 0) return -1;
    if (r < 0) return -1;
    return WIFEXITED(st) ? WEXITSTATUS(st) : 1;
}
void port_kill(long pid) { kill((pid_t)pid, SIGKILL); }
const char *port_selfexe(void) {
    static char buf[4096];
    ssize_t n = readlink("/proc/self/exe", buf, sizeof buf - 1);
    if (n <= 0) return "/proc/self/exe";
    buf[n] = 0;
    return buf;
}

#endif
