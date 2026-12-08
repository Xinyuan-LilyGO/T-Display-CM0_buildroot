#ifndef TEST_SHUTDOWN_SIGNAL_H
#define TEST_SHUTDOWN_SIGNAL_H
typedef int sig_atomic_t;
typedef unsigned sigset_t;
struct sigaction { void (*sa_handler)(int); sigset_t sa_mask; int sa_flags; };
#define SIGINT 2
#define SIGALRM 14
#define SIGTERM 15
#define SIG_UNBLOCK 1
int sigemptyset(sigset_t * set);
int sigaddset(sigset_t * set, int signum);
int sigaction(int signum, const struct sigaction * action, struct sigaction * old);
int sigprocmask(int how, const sigset_t * set, sigset_t * old);
#endif
