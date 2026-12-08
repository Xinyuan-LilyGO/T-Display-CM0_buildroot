#define _GNU_SOURCE
#define _FILE_OFFSET_BITS 64
#include "usb_speed.h"
#include "usb_storage.h"

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/sysmacros.h>
#include <time.h>
#include <unistd.h>

#define BLOCK_BYTES (1024U * 1024U)
#define RESERVE_BYTES (16 * USB_SPEED_MIB)

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_t worker;
static bool worker_joinable, cancel_requested;
static usb_speed_status_t current;
static usb_speed_device_t selected;
static double test_started;

static double now_seconds(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

int usb_speed_scan(usb_speed_device_t * devices, size_t capacity, char * error, size_t error_size)
{
    return usb_storage_scan(devices, capacity, error, error_size);
}

static bool cancelled(void)
{
    pthread_mutex_lock(&lock);
    bool result = cancel_requested;
    pthread_mutex_unlock(&lock);
    return result;
}

static void publish(usb_speed_status_t * state, double started)
{
    state->elapsed_seconds = now_seconds() - started;
    pthread_mutex_lock(&lock);
    current = *state;
    pthread_mutex_unlock(&lock);
}

static void failure(usb_speed_status_t * state, const char * action, int error)
{
    state->phase = USB_SPEED_ERROR;
    snprintf(state->message, sizeof(state->message), "%s: %s", action, strerror(error));
}

/* Unlink immediately: even a process crash cannot leave a named benchmark file.
 * The open descriptor retains the allocated data until the final close. */
static int create_test_file(int directory)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    for(unsigned int i = 0; i < 100; ++i) {
        char name[96];
        snprintf(name, sizeof(name), ".usb-speed-%ld-%ld-%ld-%u.tmp",
                 (long)getpid(), (long)ts.tv_sec, ts.tv_nsec, i);
        int fd = openat(directory, name, O_RDWR | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
        if(fd < 0) {
            if(errno == EEXIST) continue;
            return -1;
        }
        if(unlinkat(directory, name, 0) < 0) {
            int error = errno;
            close(fd);
            /* No data has been written yet. */
            (void)unlinkat(directory, name, 0);
            errno = error;
            return -1;
        }
        return fd;
    }
    errno = EEXIST;
    return -1;
}

static int transfer_block(int fd, unsigned char * buffer, size_t size, bool writing)
{
    while(size) {
        if(cancelled()) return 1;
        ssize_t n = writing ? write(fd, buffer, size) : read(fd, buffer, size);
        if(n < 0 && errno == EINTR) continue;
        if(n < 0) return -1;
        if(n == 0) { errno = EIO; return -1; }
        buffer += n;
        size -= (size_t)n;
    }
    return 0;
}

static void * run_test(void * unused)
{
    (void)unused;
    usb_speed_status_t state;
    usb_speed_poll(&state);
    double started = test_started, phase_started = 0;
    int directory = -1, fd = -1;
    unsigned char * buffer = NULL;
    struct stat st;
    struct statvfs fs;

    if(cancelled()) goto finish;
    if(!usb_storage_still_mounted(&selected)) {
        failure(&state, "USB mount changed; refresh the device list", ENODEV);
        goto finish;
    }
    if(cancelled()) goto finish;
    state.phase = USB_SPEED_PREPARING;
    snprintf(state.message, sizeof(state.message), "Checking USB storage...");
    publish(&state, started);
    directory = open(selected.mount_path, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if(directory < 0) { failure(&state, "Open USB mount", errno); goto finish; }
    if(fstat(directory, &st) < 0) { failure(&state, "Check USB mount", errno); goto finish; }
    if(major(st.st_dev) != selected.major_id || minor(st.st_dev) != selected.minor_id || !usb_storage_still_mounted(&selected)) {
        failure(&state, "USB mount changed", ENODEV); goto finish;
    }
    if(fstatvfs(directory, &fs) < 0) { failure(&state, "Check free space", errno); goto finish; }
    if(fs.f_flag & ST_RDONLY) { failure(&state, "USB is read-only", EROFS); goto finish; }
    if((uint64_t)fs.f_bavail * fs.f_frsize < state.total_bytes + RESERVE_BYTES) {
        failure(&state, "Not enough free space (16 MiB reserve required)", ENOSPC); goto finish;
    }
    if(cancelled()) goto finish;
    fd = create_test_file(directory);
    if(fd < 0) { failure(&state, "Create temporary file", errno); goto finish; }
    int flags = fcntl(fd, F_GETFL);
    if(flags < 0 || fcntl(fd, F_SETFL, flags | O_DIRECT) < 0) {
        failure(&state, "Filesystem does not support direct I/O", errno); goto finish;
    }
    int alloc_error = posix_memalign((void **)&buffer, 4096, BLOCK_BYTES);
    if(alloc_error) { failure(&state, "Allocate test buffer", alloc_error); goto finish; }

    /* Nonzero pseudo-random data avoids sparse/zero-page optimizations. Generate
     * once, outside the measurement, so small board CPUs do not time a PRNG. */
    uint32_t random = UINT32_C(0x9e3779b9);
    for(size_t i = 0; i < BLOCK_BYTES; ++i) {
        random ^= random << 13; random ^= random >> 17; random ^= random << 5;
        buffer[i] = (unsigned char)random;
    }
    state.phase = USB_SPEED_WRITING;
    snprintf(state.message, sizeof(state.message), "Writing temporary file...");
    publish(&state, started);
    phase_started = now_seconds();
    while(state.write_bytes < state.total_bytes) {
        int result = transfer_block(fd, buffer, BLOCK_BYTES, true);
        if(result > 0) goto finish;
        if(result < 0) {
            failure(&state, errno == EINVAL ? "Direct I/O unsupported by this filesystem" : "Write USB", errno);
            goto finish;
        }
        state.write_bytes += BLOCK_BYTES;
        double elapsed = now_seconds() - phase_started;
        state.write_mib_s = elapsed > 0 ? (double)state.write_bytes / USB_SPEED_MIB / elapsed : 0;
        publish(&state, started);
    }
    if(cancelled()) goto finish;
    state.phase = USB_SPEED_SYNCING;
    snprintf(state.message, sizeof(state.message), "Flushing data to the USB device...");
    publish(&state, started);
    if(fsync(fd) < 0) { failure(&state, "Flush USB data", errno); goto finish; }
    state.write_mib_s = (double)state.write_bytes / USB_SPEED_MIB / (now_seconds() - phase_started);
    state.write_complete = true;
    if(cancelled()) goto finish;
    if(lseek(fd, 0, SEEK_SET) < 0) { failure(&state, "Rewind test file", errno); goto finish; }
    state.phase = USB_SPEED_READING;
    snprintf(state.message, sizeof(state.message), "Reading with system cache bypassed...");
    publish(&state, started);
    phase_started = now_seconds();
    while(state.read_bytes < state.total_bytes) {
        int result = transfer_block(fd, buffer, BLOCK_BYTES, false);
        if(result > 0) goto finish;
        if(result < 0) { failure(&state, "Read USB", errno); goto finish; }
        state.read_bytes += BLOCK_BYTES;
        double elapsed = now_seconds() - phase_started;
        state.read_mib_s = elapsed > 0 ? (double)state.read_bytes / USB_SPEED_MIB / elapsed : 0;
        publish(&state, started);
    }
    state.read_complete = true;
    state.phase = USB_SPEED_DONE;
    snprintf(state.message, sizeof(state.message), "Test complete. Temporary file removed.");

finish:
    free(buffer);
    if(fd >= 0 && close(fd) < 0 && state.phase != USB_SPEED_ERROR)
        failure(&state, "Close test file", errno);
    if(directory >= 0) close(directory);
    if(state.phase != USB_SPEED_ERROR && state.phase != USB_SPEED_DONE) {
        state.phase = USB_SPEED_CANCELLED;
        snprintf(state.message, sizeof(state.message), "Test stopped. Temporary file removed.");
    }
    state.running = false;
    publish(&state, started);
    return NULL;
}

bool usb_speed_start(const usb_speed_device_t * device, uint64_t bytes, char * error, size_t error_size)
{
    usb_speed_status_t state;
    usb_speed_poll(&state);
    if(state.running) { snprintf(error, error_size, "A test is already running."); return false; }
    if(!device || !device->mount_id || device->read_only || bytes == 0 ||
       bytes % BLOCK_BYTES || bytes > 4096 * USB_SPEED_MIB) {
        snprintf(error, error_size, "Choose a writable, system-mounted USB device and a size from 1 to 4096 MiB.");
        return false;
    }
    if(worker_joinable) { pthread_join(worker, NULL); worker_joinable = false; }
    selected = *device;
    pthread_mutex_lock(&lock);
    memset(&current, 0, sizeof(current));
    current.phase = USB_SPEED_PREPARING;
    current.running = true;
    current.total_bytes = bytes;
    test_started = now_seconds();
    snprintf(current.message, sizeof(current.message), "Checking USB storage...");
    cancel_requested = false;
    pthread_mutex_unlock(&lock);
    int result = pthread_create(&worker, NULL, run_test, NULL);
    if(result) {
        pthread_mutex_lock(&lock);
        current.running = false;
        failure(&current, "Start test worker", result);
        snprintf(error, error_size, "%s", current.message);
        pthread_mutex_unlock(&lock);
        return false;
    }
    worker_joinable = true;
    return true;
}

void usb_speed_poll(usb_speed_status_t * status)
{
    pthread_mutex_lock(&lock);
    *status = current;
    /* A slow read/write/fsync must not freeze the visible elapsed time. */
    if(status->running) status->elapsed_seconds = now_seconds() - test_started;
    pthread_mutex_unlock(&lock);
}

void usb_speed_cancel(void)
{
    pthread_mutex_lock(&lock);
    cancel_requested = true;
    pthread_mutex_unlock(&lock);
}

void usb_speed_shutdown(void)
{
    usb_speed_cancel();
    if(worker_joinable) { pthread_join(worker, NULL); worker_joinable = false; }
}
