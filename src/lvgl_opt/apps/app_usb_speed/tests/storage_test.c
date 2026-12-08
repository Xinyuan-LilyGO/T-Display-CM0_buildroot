#define _GNU_SOURCE
#define _FILE_OFFSET_BITS 64
#include <assert.h>
#include <stdbool.h>
#include "../src/usb_speed.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <unistd.h>

/* Only the mount table and USB identity are simulated. The test never mounts
 * anything; filesystem space is queried on its own temporary directory. */
static char fixture_root[256], usb_path[512], device_path[512], mount_table[8192];
static unsigned int visible_major = 8, visible_minor = 1;
static bool table_unavailable;

static FILE * fixture_fopen(const char * path, const char * mode)
{
    if(strcmp(path, "/proc/self/mountinfo")) return fopen(path, mode);
    if(table_unavailable) { errno = EACCES; return NULL; }
    FILE * file = tmpfile();
    assert(file); fputs(mount_table, file); rewind(file); return file;
}

static char * fixture_realpath(const char * path, char * resolved)
{
    if(!strcmp(path, "/sys/dev/block/8:1")) {
        snprintf(resolved, USB_SPEED_PATH_MAX, "%s/1-2:1.0/host0/block/sda/sda1", device_path);
        return resolved;
    }
    if(!strncmp(path, "/sys/dev/block/", 15)) { errno = ENOENT; return NULL; }
    return realpath(path, resolved);
}

static int fixture_stat(const char * path, struct stat * st)
{
    if(!strcmp(path, "/dev/sda1")) {
        memset(st, 0, sizeof(*st));
        st->st_mode = S_IFBLK | 0600;
        st->st_rdev = makedev(8, 1);
        return 0;
    }
    int result = stat(path, st);
    if(!result && !strcmp(path, fixture_root)) st->st_dev = makedev(visible_major, visible_minor);
    return result;
}

#define fopen fixture_fopen
#define realpath fixture_realpath
#define stat(path, st) fixture_stat(path, st)
#include "../src/usb_storage.c"
#undef fopen
#undef realpath
#undef stat

static void put(const char * directory, const char * name, const char * text)
{
    char path[1024];
    snprintf(path, sizeof(path), "%s/%s", directory, name);
    FILE * file = fopen(path, "w");
    assert(file); fputs(text, file); fclose(file);
}

static void erase(const char * directory, const char * name)
{
    char path[1024];
    snprintf(path, sizeof(path), "%s/%s", directory, name);
    assert(unlink(path) == 0);
}

int main(void)
{
    strcpy(fixture_root, "/tmp/usb-storage-test-XXXXXX");
    assert(mkdtemp(fixture_root));
    snprintf(usb_path, sizeof(usb_path), "%s/usb1", fixture_root);
    snprintf(device_path, sizeof(device_path), "%s/usb1/1-2", fixture_root);
    assert(mkdir(usb_path, 0700) == 0 && mkdir(device_path, 0700) == 0);
    put(device_path, "uevent", "DEVTYPE=usb_device\n");
    put(device_path, "speed", "480\n");
    usb_speed_device_t devices[4], selected;
    char error[256];
    /* A USB device exists, but only the system mount table can make it visible. */
    assert(usb_storage_scan(devices, 4, error, sizeof(error)) == 0);
    snprintf(mount_table, sizeof(mount_table), "700 1 8:1 / %s rw - ext4 /dev/sda1 rw\n", fixture_root);
    assert(usb_storage_scan(devices, 4, error, sizeof(error)) == 1);
    assert(!strcmp(devices[0].source, "/dev/sda1") && devices[0].mount_id == 700);
    assert(devices[0].free_bytes > 0 && devices[0].link_kbps == 480000);
    selected = devices[0];
    assert(usb_storage_still_mounted(&selected));
    assert(usb_storage_scan(devices, 0, error, sizeof(error)) == 0);

    /* Matching an earlier bind mount must not hide the selected mount. */
    snprintf(mount_table, sizeof(mount_table),
             "699 1 8:1 / %s rw - ext4 /dev/sda1 rw\n"
             "700 1 8:1 / %s rw - ext4 /dev/sda1 rw\n", fixture_root, fixture_root);
    assert(usb_storage_scan(devices, 4, error, sizeof(error)) == 1);
    assert(usb_storage_still_mounted(&selected));
    snprintf(mount_table, sizeof(mount_table), "701 1 8:1 / %s rw - ext4 /dev/sda1 rw\n", fixture_root);
    assert(!usb_storage_still_mounted(&selected));
    mount_table[0] = 0;
    assert(!usb_storage_still_mounted(&selected));
    assert(usb_storage_scan(devices, 4, error, sizeof(error)) == 0);
    selected.mount_id = 0;
    assert(!usb_storage_still_mounted(&selected));

    snprintf(mount_table, sizeof(mount_table), "702 1 8:1 / %s ro - ext4 /dev/sda1 rw\n", fixture_root);
    assert(usb_storage_scan(devices, 4, error, sizeof(error)) == 1 && devices[0].read_only);
    assert(!usb_storage_still_mounted(&devices[0]));

    /* FUSE's virtual filesystem ID resolves via its physical /dev source. */
    visible_major = 0; visible_minor = 99;
    snprintf(mount_table, sizeof(mount_table), "703 1 0:99 / %s rw - fuseblk /dev/sda1 rw\n", fixture_root);
    assert(usb_storage_scan(devices, 4, error, sizeof(error)) == 1);
    assert(devices[0].link_kbps == 480000 && usb_storage_still_mounted(&devices[0]));
    selected = devices[0];
    visible_major = 1;
    assert(usb_storage_scan(devices, 4, error, sizeof(error)) == 0);
    assert(!usb_storage_still_mounted(&selected));
    snprintf(mount_table, sizeof(mount_table), "704 1 8:1 / / rw - ext4 /dev/sda1 rw\n");
    assert(usb_storage_scan(devices, 4, error, sizeof(error)) == 0);
    snprintf(mount_table, sizeof(mount_table), "705 1 179:1 / %s rw - ext4 /dev/mmcblk0p1 rw\n", fixture_root);
    assert(usb_storage_scan(devices, 4, error, sizeof(error)) == 0);
    table_unavailable = true;
    assert(usb_storage_scan(devices, 4, error, sizeof(error)) == -1 && error[0]);
    assert(!usb_storage_still_mounted(&selected));

    erase(device_path, "uevent"); erase(device_path, "speed");
    assert(rmdir(device_path) == 0 && rmdir(usb_path) == 0 && rmdir(fixture_root) == 0);
    puts("System mount discovery, disappearance, replacement, FUSE and read-only checks passed.");
    return 0;
}
