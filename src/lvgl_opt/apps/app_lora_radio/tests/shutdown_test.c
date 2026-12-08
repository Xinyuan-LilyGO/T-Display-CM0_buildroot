#include <assert.h>
#include <setjmp.h>
#include <stdio.h>
#include <signal.h>
#include "../src/app_shutdown.h"

static struct sigaction handlers[32];
static unsigned alarms, unblocked;
static int exit_status, fail_signal;
static jmp_buf forced_exit;
int sigemptyset(sigset_t * set) { *set = 0; return 0; }
int sigaddset(sigset_t * set, int signum) { *set |= 1U << signum; return 0; }
int sigaction(int signum, const struct sigaction * action, struct sigaction * old) {
    assert(!old);
    if(signum == fail_signal) return -1;
    handlers[signum] = *action; return 0;
}
int sigprocmask(int how, const sigset_t * set, sigset_t * old) {
    assert(how == SIG_UNBLOCK && !old); unblocked = *set; return 0;
}
unsigned alarm(unsigned seconds) { assert(seconds == 2); ++alarms; return 0; }
void _exit(int status) { exit_status = status; longjmp(forced_exit, 1); }
int main(void) {
    fail_signal = SIGALRM;
    assert(app_shutdown_install() == -1);
    fail_signal = 0;
    assert(app_shutdown_install() == 0 && !app_shutdown_requested());
    assert(unblocked == ((1U << SIGINT) | (1U << SIGTERM) | (1U << SIGALRM)));
    assert(handlers[SIGTERM].sa_flags == 0 && handlers[SIGINT].sa_flags == 0);
    handlers[SIGTERM].sa_handler(SIGTERM);
    assert(app_shutdown_requested() && alarms == 1);
    handlers[SIGINT].sa_handler(SIGINT);
    app_shutdown_begin();
    assert(alarms == 1); // Repeated exit requests must not postpone the deadline.
    if(setjmp(forced_exit) == 0) {
        handlers[SIGALRM].sa_handler(SIGALRM);
        assert(0);
    }
    assert(exit_status == 128 + SIGALRM);
    puts("Exit handlers, non-restarted waits and one-shot fallback passed (mock OS).");
    return 0;
}
