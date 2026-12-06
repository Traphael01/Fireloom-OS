// Fire Loom libc_misc.c
#include <stdbool.h>
// Implementa: funzioni POSIX rimanenti che CPython usa ma non rientrano
// negli altri file: sys/resource, sys/time extra, wait, network stub, dlfcn stub

#include "libc/errno.h"
#include "libc/unistd.h"
#include "libc/signal.h"
#include "libc/sys/resource.h"
#include "libc/sys/time.h"
#include "libc/sys/wait.h"
#include "libc/time.h"
#include "libc/stdlib.h"
#include "malloc.h"
#include "string.h"

extern int errno;

// ─── sys/resource ─────────────────────────────────────────────────────────────
int getrlimit(int resource, struct rlimit *rlim) {
    if (!rlim) { errno=EINVAL; return -1; }
    switch (resource) {
    case RLIMIT_NOFILE:
        rlim->rlim_cur = 64;
        rlim->rlim_max = 64;
        break;
    case RLIMIT_STACK:
        rlim->rlim_cur = 8*1024*1024;
        rlim->rlim_max = RLIM_INFINITY;
        break;
    case RLIMIT_AS:
    case RLIMIT_DATA:
        rlim->rlim_cur = RLIM_INFINITY;
        rlim->rlim_max = RLIM_INFINITY;
        break;
    default:
        rlim->rlim_cur = RLIM_INFINITY;
        rlim->rlim_max = RLIM_INFINITY;
        break;
    }
    return 0;
}

int setrlimit(int resource, const struct rlimit *rlim) {
    (void)resource; (void)rlim;
    return 0;
}

int getrusage(int who, struct rusage *usage) {
    (void)who;
    if (!usage) { errno=EINVAL; return -1; }
    memset(usage, 0, sizeof(*usage));
    return 0;
}

// ─── sys/time extra ───────────────────────────────────────────────────────────
int settimeofday(const struct timeval *tv, const struct timezone *tz) {
    (void)tv; (void)tz; return 0;
}

int getitimer(int which, struct itimerval *curr_value) {
    (void)which;
    if (curr_value) memset(curr_value, 0, sizeof(*curr_value));
    return 0;
}

int setitimer(int which, const struct itimerval *new_value, struct itimerval *old_value) {
    (void)which; (void)new_value;
    if (old_value) memset(old_value, 0, sizeof(*old_value));
    return 0;
}

// ─── wait ─────────────────────────────────────────────────────────────────────
pid_t wait(int *status) {
    if (status) *status = 0;
    errno = ECHILD;
    return -1;
}

// ─── msync / mlock / munlock ──────────────────────────────────────────────────
int msync(void *addr, size_t length, int flags) { (void)addr;(void)length;(void)flags; return 0; }
int mlock(const void *addr, size_t len)         { (void)addr;(void)len; return 0; }
int munlock(const void *addr, size_t len)       { (void)addr;(void)len; return 0; }

// ─── dlfcn.h stub (CPython importa moduli dinamici) ──────────────────────────
// Su FireLoom non abbiamo dynamic loading — i moduli C sono compilati dentro
// Definiamo le funzioni così CPython compila senza errori
#define RTLD_LAZY   1
#define RTLD_NOW    2
#define RTLD_GLOBAL 256
#define RTLD_LOCAL  0

void *dlopen(const char *filename, int flag) {
    (void)filename; (void)flag;
    errno = ENOSYS;
    return NULL;
}

void *dlsym(void *handle, const char *symbol) {
    (void)handle; (void)symbol;
    errno = ENOSYS;
    return NULL;
}

int dlclose(void *handle) {
    (void)handle;
    return 0;
}

char *dlerror(void) {
    return "dynamic loading not supported on FireLoom";
}

// ─── socket stub (CPython socket module) ─────────────────────────────────────
// Ritorni -1 / ENOSYS per tutto — CPython gestisce il fallback
int socket(int domain, int type, int protocol) { (void)domain;(void)type;(void)protocol; errno=ENOSYS; return -1; }
int connect(int s, const void *a, unsigned int l) { (void)s;(void)a;(void)l; errno=ENOSYS; return -1; }
int bind(int s, const void *a, unsigned int l)    { (void)s;(void)a;(void)l; errno=ENOSYS; return -1; }
int listen(int s, int b)                          { (void)s;(void)b; errno=ENOSYS; return -1; }
int accept(int s, void *a, unsigned int *l)       { (void)s;(void)a;(void)l; errno=ENOSYS; return -1; }
long send(int s, const void *b, size_t l, int f)  { (void)s;(void)b;(void)l;(void)f; errno=ENOSYS; return -1; }
long recv(int s, void *b, size_t l, int f)        { (void)s;(void)b;(void)l;(void)f; errno=ENOSYS; return -1; }
int setsockopt(int s, int l, int o, const void *v, unsigned int vl) { (void)s;(void)l;(void)o;(void)v;(void)vl; errno=ENOSYS; return -1; }
int getsockopt(int s, int l, int o, void *v, unsigned int *vl) { (void)s;(void)l;(void)o;(void)v;(void)vl; errno=ENOSYS; return -1; }
int getsockname(int s, void *a, unsigned int *l) { (void)s;(void)a;(void)l; errno=ENOSYS; return -1; }
int getpeername(int s, void *a, unsigned int *l) { (void)s;(void)a;(void)l; errno=ENOSYS; return -1; }
int shutdown(int s, int h) { (void)s;(void)h; errno=ENOSYS; return -1; }

// ─── select / poll stub ───────────────────────────────────────────────────────
typedef struct { unsigned long fds_bits[16]; } fd_set;
#define FD_ZERO(s)   memset(s,0,sizeof(fd_set))
#define FD_SET(n,s)  ((s)->fds_bits[(n)/64] |=  (1UL<<((n)%64)))
#define FD_CLR(n,s)  ((s)->fds_bits[(n)/64] &= ~(1UL<<((n)%64)))
#define FD_ISSET(n,s)(((s)->fds_bits[(n)/64] &  (1UL<<((n)%64)))!=0)

int select(int nfds, fd_set *r, fd_set *w, fd_set *e, struct timeval *tv) {
    (void)nfds;(void)r;(void)w;(void)e;(void)tv;
    // stdin sempre pronto (se stdin richiesto)
    if (r) { FD_ZERO(r); FD_SET(0, r); }
    if (w) { FD_ZERO(w); FD_SET(1, w); FD_SET(2, w); }
    if (e) FD_ZERO(e);
    return 1;
}

struct pollfd { int fd; short events; short revents; };
#define POLLIN  1
#define POLLOUT 4
#define POLLERR 8

int poll(struct pollfd *fds, unsigned long nfds, int timeout) {
    (void)timeout;
    int ready = 0;
    for (unsigned long i=0; i<nfds; i++) {
        fds[i].revents = 0;
        if (fds[i].fd<=2) { fds[i].revents = fds[i].events & (POLLIN|POLLOUT); ready++; }
    }
    return ready;
}

// ─── ioctl stub ───────────────────────────────────────────────────────────────
int ioctl(int fd, unsigned long request, ...) {
    (void)fd; (void)request;
    errno = ENOTTY;
    return -1;
}

// ─── errno.h extra ────────────────────────────────────────────────────────────
#define EAGAIN  11
#define ECHILD  10
int *__errno_location(void) { return &errno; }

// ─── misc CPython internals ───────────────────────────────────────────────────
// Py_FatalError chiama abort — ridirigiamo al panic kernel
void Py_FatalError(const char *msg) {
    extern void kernel_panic(const char*, unsigned int, unsigned long long);
    kernel_panic(msg, 0xDEAD1234, 0);
}

// confstr (usato da distutils)
int confstr(int name, char *buf, size_t len) { (void)name; if(buf&&len)buf[0]='\0'; return 0; }
long pathconf(const char *path, int name)    { (void)path;(void)name; return -1; }
long fpathconf(int fd, int name)             { (void)fd;(void)name; return -1; }

// uname stub
struct utsname {
    char sysname[65];
    char nodename[65];
    char release[65];
    char version[65];
    char machine[65];
};

int uname(struct utsname *buf) {
    if (!buf) { errno=EINVAL; return -1; }
    memset(buf, 0, sizeof(*buf));
    memcpy(buf->sysname,  "FireLoom", 8);
    memcpy(buf->nodename, "fireloom", 8);
    memcpy(buf->release,  "1.0.0", 5);
    memcpy(buf->version,  "#1", 2);
    memcpy(buf->machine,  "x86_64", 6);
    return 0;
}

// getgroups stub
int getgroups(int size, unsigned int *list) {
    (void)size; (void)list;
    return 0;
}
