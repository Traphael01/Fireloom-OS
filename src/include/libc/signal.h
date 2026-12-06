/* Fire Loom signal.h - signal handling */
#ifndef _SIGNAL_H
#define _SIGNAL_H

#include <stdint.h>

typedef void (*sighandler_t)(int);

#define SIG_DFL ((sighandler_t)0)
#define SIG_IGN ((sighandler_t)1)
#define SIG_ERR ((sighandler_t)-1)

#define SIGHUP    1
#define SIGINT    2
#define SIGQUIT   3
#define SIGILL   4
#define SIGTRAP  5
#define SIGABRT   6
#define SIGBUS   7
#define SIGFPE   8
#define SIGKILL  9
#define SIGUSR1 10
#define SIGSEGV 11
#define SIGUSR2 12
#define SIGPIPE 13
#define SIGALRM 14
#define SIGTERM 15
#define SIGCHLD 17
#define SIGCONT 18
#define SIGSTOP 19
#define SIGTSTP 20
#define NSIG    32

typedef uint64_t sigset_t;

struct sigaction {
    sighandler_t sa_handler;
    uint64_t sa_flags;
    sigset_t sa_mask;
};

int raise(int sig);
sighandler_t signal(int signum, sighandler_t handler);
int sigemptyset(sigset_t *s);
int sigfillset(sigset_t *s);
int sigaddset(sigset_t *s, int n);
int sigdelset(sigset_t *s, int n);
int sigismember(const sigset_t *s, int n);
int sigprocmask(int h, const sigset_t *s, sigset_t *o);
int sigpending(sigset_t *s);
int sigsuspend(const sigset_t *m);
int sigaction(int signum, const struct sigaction *act, struct sigaction *oldact);

#endif