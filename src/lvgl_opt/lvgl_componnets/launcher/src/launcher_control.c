#define _GNU_SOURCE

#include "launcher_control.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

static int control_fd = -1;
static char control_path[sizeof(((struct sockaddr_un *)0)->sun_path)];
static pthread_t control_thread;
static pthread_mutex_t control_lock = PTHREAD_MUTEX_INITIALIZER;
static launcher_control_handler_t control_handler;
static void * control_user_data;
static bool control_thread_started;
static bool control_stopping;

static void trim_command(char * command);

static int ensure_socket_directory(const char * socket_path)
{
    char directory[sizeof(control_path)];
    snprintf(directory, sizeof(directory), "%s", socket_path);
    char * separator = strrchr(directory, '/');
    if(separator == NULL || separator == directory) return 0;
    *separator = 0;

    if(mkdir(directory, 0755) == 0 || errno == EEXIST) return 0;
    return -1;
}

static int remove_stale_socket(const char * socket_path)
{
    struct stat info;
    if(lstat(socket_path, &info) != 0) return errno == ENOENT ? 0 : -1;
    if(!S_ISSOCK(info.st_mode)) {
        errno = EEXIST;
        return -1;
    }
    return unlink(socket_path);
}

static bool should_stop(void)
{
    pthread_mutex_lock(&control_lock);
    bool stopping = control_stopping;
    pthread_mutex_unlock(&control_lock);
    return stopping;
}

static void dispatch_command(char * command)
{
    trim_command(command);
    if(strcmp(command, "HOME") == 0 && control_handler != NULL) {
        control_handler(LAUNCHER_CONTROL_HOME, control_user_data);
    }
}

static void * control_thread_main(void * user_data)
{
    (void)user_data;

    while(!should_stop()) {
        struct pollfd descriptor = {
            .fd = control_fd,
            .events = POLLIN,
        };
        int poll_result = poll(&descriptor, 1, 250);
        if(poll_result < 0) {
            if(errno == EINTR) continue;
            break;
        }
        if(poll_result == 0) continue;
        if(descriptor.revents & (POLLERR | POLLHUP | POLLNVAL)) break;
        if(!(descriptor.revents & POLLIN)) continue;

        for(;;) {
            char command[64];
            ssize_t length = recv(control_fd, command, sizeof(command) - 1, 0);
            if(length < 0) {
                if(errno == EINTR) continue;
                if(errno == EAGAIN || errno == EWOULDBLOCK) break;
                return NULL;
            }
            command[length] = 0;
            dispatch_command(command);
        }
    }
    return NULL;
}

void launcher_control_stop(void)
{
    pthread_mutex_lock(&control_lock);
    control_stopping = true;
    pthread_mutex_unlock(&control_lock);

    if(control_thread_started && !pthread_equal(pthread_self(), control_thread)) {
        pthread_join(control_thread, NULL);
        control_thread_started = false;
    }

    if(control_fd >= 0) {
        close(control_fd);
        control_fd = -1;
    }
    if(control_path[0] != 0) {
        unlink(control_path);
        control_path[0] = 0;
    }
}

int launcher_control_start(const char * socket_path,
                           launcher_control_handler_t handler,
                           void * user_data)
{
    if(socket_path == NULL || socket_path[0] == 0 || handler == NULL ||
       strlen(socket_path) >= sizeof(control_path)) {
        errno = EINVAL;
        return -1;
    }

    if(control_fd >= 0 || control_thread_started) {
        errno = EALREADY;
        return -1;
    }

    if(ensure_socket_directory(socket_path) != 0 ||
       remove_stale_socket(socket_path) != 0) {
        return -1;
    }

    int fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if(fd < 0) return -1;

    struct sockaddr_un address;
    memset(&address, 0, sizeof(address));
    address.sun_family = AF_UNIX;
    snprintf(address.sun_path, sizeof(address.sun_path), "%s", socket_path);

    if(bind(fd, (const struct sockaddr *)&address, sizeof(address)) != 0 ||
       chmod(socket_path, 0660) != 0) {
        int saved_errno = errno;
        close(fd);
        unlink(socket_path);
        errno = saved_errno;
        return -1;
    }

    control_fd = fd;
    snprintf(control_path, sizeof(control_path), "%s", socket_path);
    control_handler = handler;
    control_user_data = user_data;
    control_stopping = false;

    int thread_result = pthread_create(&control_thread, NULL, control_thread_main, NULL);
    if(thread_result != 0) {
        launcher_control_stop();
        errno = thread_result;
        return -1;
    }
    control_thread_started = true;
    atexit(launcher_control_stop);
    return 0;
}

static void trim_command(char * command)
{
    char * start = command;
    while(*start != 0 && isspace((unsigned char)*start)) start++;
    if(start != command) memmove(command, start, strlen(start) + 1);

    size_t length = strlen(command);
    while(length > 0 && isspace((unsigned char)command[length - 1])) {
        command[--length] = 0;
    }
}
