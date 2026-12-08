#define _POSIX_C_SOURCE 200809L
#include "app_shutdown.h"
#include <signal.h>
#include <unistd.h>

static volatile sig_atomic_t stopping;

void app_shutdown_begin(void)
{
    if(!stopping) {
        stopping = 1;
        alarm(2);
    }
}

static void stop_requested(int signum)
{
    (void)signum;
    app_shutdown_begin();
}

static void force_exit(int signum)
{
    (void)signum;
    /* No LVGL, stdio, mutexes or GPIO ioctls in a signal handler. The kernel
     * closes our descriptors; radio-manager sees the actual process exit. */
    _exit(128 + SIGALRM);
}

int app_shutdown_install(void)
{
    struct sigaction action = {0};
    sigemptyset(&action.sa_mask);
    sigaddset(&action.sa_mask, SIGINT);
    sigaddset(&action.sa_mask, SIGTERM);
    action.sa_handler = force_exit;
    if(sigaction(SIGALRM, &action, NULL) < 0) return -1;
    action.sa_handler = stop_requested;
    /* Deliberately omit SA_RESTART, so an interrupted wait can unwind. */
    if(sigaction(SIGINT, &action, NULL) < 0 || sigaction(SIGTERM, &action, NULL) < 0) return -1;
    sigaddset(&action.sa_mask, SIGALRM);
    return sigprocmask(SIG_UNBLOCK, &action.sa_mask, NULL);
}

int app_shutdown_requested(void)
{
    return stopping != 0;
}
