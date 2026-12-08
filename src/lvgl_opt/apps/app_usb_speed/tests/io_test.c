#define _GNU_SOURCE
#define _FILE_OFFSET_BITS 64
#include <assert.h>
#include <dirent.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <unistd.h>

/* Device discovery is simulated; fsync can be held briefly before executing
 * the real flush. File I/O, threading and cleanup execute production code. */
static char mount_table[8192];
static pthread_mutex_t sync_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t sync_cond = PTHREAD_COND_INITIALIZER;
static bool hold_sync, sync_entered;

static int fixture_fsync(int fd)
{
    pthread_mutex_lock(&sync_lock);
    sync_entered = true;
    while(hold_sync) pthread_cond_wait(&sync_cond, &sync_lock);
    pthread_mutex_unlock(&sync_lock);
    return fsync(fd);
}

static FILE * fixture_fopen(const char * path, const char * mode)
{
    if(strcmp(path, "/proc/self/mountinfo")) return fopen(path, mode);
    FILE * file = tmpfile();
    assert(file);
    fputs(mount_table, file);
    rewind(file);
    return file;
}
static char * fixture_realpath(const char * path, char * resolved)
{
    if(strncmp(path, "/sys/dev/block/", 15)) return realpath(path, resolved);
    strcpy(resolved, "/sys/devices/test/usb1/1-1/block/test");
    return resolved;
}
#define fopen fixture_fopen
#define realpath fixture_realpath
#define fsync fixture_fsync
#include "../src/usb_storage.c"
#include "../src/usb_speed.c"
#undef fopen
#undef realpath
#undef fsync

static void wait_sync(void)
{
    for(int i = 0; i < 10000; ++i) {
        pthread_mutex_lock(&sync_lock);
        bool entered = sync_entered;
        pthread_mutex_unlock(&sync_lock);
        if(entered) return;
        usleep(1000);
    }
    assert(!"worker did not reach fsync");
}

static void release_sync(void)
{
    pthread_mutex_lock(&sync_lock);
    hold_sync = false;
    pthread_cond_signal(&sync_cond);
    pthread_mutex_unlock(&sync_lock);
}

static usb_speed_status_t wait_done(void)
{
    usb_speed_status_t state;
    for(int i = 0; i < 10000; ++i) {
        usb_speed_poll(&state);
        if(!state.running) return state;
        usleep(1000);
    }
    assert(!"worker timed out");
    return state;
}

static void assert_clean(const char * path)
{
    DIR * dir = opendir(path);
    assert(dir);
    struct dirent * entry;
    while((entry = readdir(dir))) assert(strncmp(entry->d_name, ".usb-speed-", 11));
    closedir(dir);
}

int main(void)
{
    char directory[] = "/tmp/usb-speed-test-XXXXXX", error[256];
    assert(mkdtemp(directory));
    struct stat st;
    assert(stat(directory, &st) == 0);
    snprintf(mount_table, sizeof(mount_table), "123 1 %u:%u / %s rw - ext4 /dev/test rw\n",
             major(st.st_dev), minor(st.st_dev), directory);
    usb_speed_device_t device;
    assert(usb_speed_scan(&device, 1, error, sizeof(error)) == 1);
    char keep_path[256];
    snprintf(keep_path, sizeof(keep_path), "%s/existing.txt", directory);
    FILE * keep = fopen(keep_path, "w");
    assert(keep); fputs("keep this file", keep); fclose(keep);

    assert(!usb_speed_start(&device, 0, error, sizeof(error)));
    assert(!usb_speed_start(&device, USB_SPEED_MIB + 1, error, sizeof(error)));
    usb_speed_device_t unmounted = device;
    unmounted.mount_id = 0;
    assert(!usb_speed_start(&unmounted, USB_SPEED_MIB, error, sizeof(error)));
    assert_clean(directory);
    hold_sync = true;
    assert(usb_speed_start(&device, 8 * USB_SPEED_MIB, error, sizeof(error)));
    wait_sync();
    usb_speed_status_t state;
    usb_speed_poll(&state);
    assert(state.phase == USB_SPEED_SYNCING && !state.write_complete);
    double elapsed = state.elapsed_seconds;
    usleep(50000);
    usb_speed_poll(&state);
    assert(state.elapsed_seconds >= elapsed + 0.03);
    assert(state.phase == USB_SPEED_SYNCING && !state.write_complete);
    release_sync();
    state = wait_done();
    /* Direct I/O is a deliberate requirement; this test must run on a capable FS. */
    if(state.phase != USB_SPEED_DONE) fprintf(stderr, "%s\n", state.message);
    assert(state.phase == USB_SPEED_DONE && state.write_complete && state.read_complete);
    assert(state.write_bytes == 8 * USB_SPEED_MIB && state.read_bytes == state.write_bytes);
    assert(state.write_mib_s > 0 && state.read_mib_s > 0);
    assert_clean(directory);

    assert(usb_speed_start(&device, 1024 * USB_SPEED_MIB, error, sizeof(error)));
    usb_speed_cancel();
    state = wait_done();
    assert(state.phase == USB_SPEED_CANCELLED);
    assert_clean(directory);

    pthread_mutex_lock(&sync_lock);
    hold_sync = true;
    sync_entered = false;
    pthread_mutex_unlock(&sync_lock);
    assert(usb_speed_start(&device, 8 * USB_SPEED_MIB, error, sizeof(error)));
    wait_sync();
    usb_speed_cancel();
    release_sync();
    state = wait_done();
    assert(state.phase == USB_SPEED_CANCELLED && state.write_complete && state.read_bytes == 0);
    assert_clean(directory);

    device.mount_id++;
    assert(usb_speed_start(&device, USB_SPEED_MIB, error, sizeof(error)));
    state = wait_done();
    assert(state.phase == USB_SPEED_ERROR && strstr(state.message, "mount changed"));
    assert_clean(directory);
    device.read_only = true;
    assert(!usb_speed_start(&device, USB_SPEED_MIB, error, sizeof(error)));
    keep = fopen(keep_path, "r");
    char content[32] = "";
    assert(keep && fgets(content, sizeof(content), keep)); fclose(keep);
    assert(!strcmp(content, "keep this file"));
    usb_speed_shutdown();
    assert(unlink(keep_path) == 0 && rmdir(directory) == 0);
    puts("Real direct I/O, cancellation, mount replacement and cleanup passed.");
    return 0;
}
