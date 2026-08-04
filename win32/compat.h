/* hch Windows portability layer — single include used by hch.c.
 * On POSIX this header is a no-op passthrough; on _WIN32 it shims the APIs
 * hch uses. Goal: hch.c stays ONE source file with no Win32 branches except
 * through these macros/helpers. */
#ifndef HCH_COMPAT_H
#define HCH_COMPAT_H

#include <stdio.h>

#ifdef _WIN32
#  include <windows.h>
#  include <io.h>
#  include <direct.h>
#  include <process.h>

#  define mkdir(p, m)        _mkdir(p)
#  define port_mkdir         compat_mkdir_p
#  define isatty(fd)         _isatty(fd)
#  define access             _access
#  define strcasecmp         _stricmp
#  define strncasecmp        _strnicmp
#  define popen              _popen
#  define pclose             _pclose
#  define usleep(us)         Sleep((us) / 1000 < 1 ? 1 : (us) / 1000)
#  define getpid             _getpid
#  define SIGHUP             9
#  define WIFEXITED(s)       1
#  define WEXITSTATUS(s)     (s)
#  define WNOHANG            1
#  define PATH_SEP           '\\'

   int  compat_setenv(const char *name, const char *val, int overwrite);
   int  compat_unsetenv(const char *name);
   int  compat_mkdir_p(const char *path);          /* mkdir -p, 0777 ignored */
   const char *port_home(void);                    /* HOME or USERPROFILE */
   /* shell command form for popen/system: POSIX "sh -c", Windows "cmd /c" */
   const char *port_shell_flag(void);              /* "-c" or "/c" */
   const char *port_shell(void);                   /* "sh" or getenv(COMSPEC) */
#  define setenv(n, v, o)    compat_setenv(n, v, o)
#  define unsetenv(n)        compat_unsetenv(n)

#else /* POSIX */
#  include <unistd.h>
#  define port_mkdir         compat_mkdir_p
#  define PATH_SEP           '/'
   int  compat_mkdir_p(const char *path);
#  define port_home()        getenv("HOME")
#endif

/* ---- portable process spawn (replaces fork+exec on all platforms) ---- */

typedef struct {
    long pid;
    int in_fd, out_fd;        /* valid when SPAWN_PIPES */
#ifdef _WIN32
    void *hproc;
#endif
} PortProc;

#define SPAWN_DETACH   1      /* no console/session tie (POSIX: setsid) */
#define SPAWN_PIPES    2      /* fill in_fd/out_fd */
#define SPAWN_OUTFILE  4      /* child stdout+stderr → outfile (truncated) */

long port_spawn(char *const argv[], const char *cwd, const char *outfile, PortProc *pp, int flags);
int  port_wait(long pid, int block);    /* exit code, or -1 if still running (block=0) */
void port_kill(long pid);
const char *port_selfexe(void);         /* static buffer: path of running executable */

/* atomic-file replace: POSIX rename replaces; MSVCRT rename fails if dst exists */
int port_rename(const char *tmp, const char *dst);

/* portable line reader — replaces getline() everywhere (works on both).
 * Returns malloc'd line WITHOUT trailing newline, len excluding NUL in *len
 * (may be NULL). NULL on EOF. */
char *h_getline(FILE *f, size_t *len);

/* portable wildcards — replaces fnmatch(3) and glob(3) on all platforms */
int h_fnmatch(const char *pat, const char *str);          /* 0 = match (fnmatch convention) */
int hch_glob(const char *pattern, char *out, size_t outcap, int cap);  /* count; out = lines */

/* wait up to ms for a pipe stream to have data; >0 ready, 0 timeout, <0 error.
 * POSIX: poll(fileno). _WIN32: PeekNamedPipe on the CRT handle. */
int port_pipe_ready(FILE *f, int ms);

/* thread-safe localtime/gmtime, one call shape for both platforms.
 * Evaluate to nonzero on success and fill *out. */
#ifdef _WIN32
#  define h_localtime(t, out)  (localtime_s((out), (t)) == 0)
#  define h_gmtime(t, out)     (gmtime_s((out), (t)) == 0)
#else
#  define h_localtime(t, out)  (localtime_r((t), (out)) != NULL)
#  define h_gmtime(t, out)     (gmtime_r((t), (out)) != NULL)
#endif

#endif
