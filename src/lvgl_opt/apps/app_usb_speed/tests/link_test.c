#include <assert.h>
#include <stdbool.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include "usb_link.h"

#ifdef _WIN32
#include <direct.h>
#include <process.h>
#define make_dir(path) _mkdir(path)
#define remove_dir(path) _rmdir(path)
#define process_id() _getpid()
#else
#include <sys/stat.h>
#include <unistd.h>
#define make_dir(path) mkdir(path, 0700)
#define remove_dir(path) rmdir(path)
#define process_id() getpid()
#endif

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
    assert(remove(path) == 0);
}

int main(void)
{
    char root[96], hub[192], leaf[256], sibling[256], controller[128], block[512], other[512];
    bool created = false;
    for(int i = 0; i < 100; ++i) {
        snprintf(root, sizeof(root), "usb-link-fixture-%ld-%d", (long)process_id(), i);
        if(make_dir(root) == 0) { created = true; break; }
        assert(errno == EEXIST);
    }
    assert(created);
    snprintf(controller, sizeof(controller), "%s/usb1", root);
    snprintf(hub, sizeof(hub), "%s/1-1", controller);
    snprintf(leaf, sizeof(leaf), "%s/1-1.2", hub);
    snprintf(sibling, sizeof(sibling), "%s/1-1.3", hub);
    assert(make_dir(controller) == 0 && make_dir(hub) == 0);
    assert(make_dir(leaf) == 0 && make_dir(sibling) == 0);
    /* The canonical ancestry includes interface names with colon suffixes. */
    snprintf(block, sizeof(block), "%s/1-1.2:1.0/host0/target0:0:0/0:0:0:0/block/sda/sda1", leaf);
    snprintf(other, sizeof(other), "%s/1-1.3:1.0/host1/block/sdb/sdb1", sibling);
    put(controller, "uevent", "DEVTYPE=usb_device\n"); put(controller, "speed", "5000\n");
    put(hub, "uevent", "DEVTYPE=usb_device\n"); put(hub, "speed", "5000\n");
    put(leaf, "uevent", "MAJOR=189\nDEVTYPE=usb_device\nPRODUCT=1234/5678/1\n");
    put(sibling, "uevent", "DEVTYPE=usb_device\n"); put(sibling, "speed", "480\n");

    const struct { const char * value; uint32_t kbps; } cases[] = {
        {"480\n", 480000}, {"12\n", 12000}, {"1.5\n", 1500},
        {"5000\n", 5000000}, {"10000\n", 10000000}, {"20000\n", 20000000},
        {"480.000\n", 480000}, {"40000\n", 40000000},
        {"", 0}, {"-1\n", 0}, {"0\n", 0}, {"nan\n", 0}, {"480junk\n", 0},
        {"480\n5000\n", 0}, {"999999999999999999999999\n", 0}, {"12.0001\n", 0}
    };
    for(size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        put(leaf, "speed", cases[i].value);
        assert(usb_link_read_kbps(block) == cases[i].kbps);
        assert(usb_link_read_kbps(other) == 480000);
    }
    erase(leaf, "speed");
    assert(usb_link_read_kbps(block) == 0); /* No upstream 5000 Mbps fallback. */
    put(leaf, "speed", "12\n"); erase(leaf, "uevent");
    assert(usb_link_read_kbps(block) == 0);
    put(leaf, "uevent", "DEVTYPE=usb_interface\n");
    assert(usb_link_read_kbps(block) == 0);
    snprintf(block, sizeof(block), "%s/host0/block/sda", controller);
    assert(usb_link_read_kbps(block) == 0); /* Do not use the root-hub speed. */
    assert(usb_link_read_kbps(NULL) == 0);
    char text[128];
    usb_link_format(480000, text, sizeof(text));
    assert(strstr(text, "2.0 High-Speed") && strstr(text, "480 Mbps"));
    usb_link_format(12000, text, sizeof(text));
    assert(strstr(text, "Full-Speed") && strstr(text, "12 Mbps"));
    usb_link_format(1500, text, sizeof(text)); assert(strstr(text, "1.5 Mbps"));
    usb_link_format(0, text, sizeof(text)); assert(strstr(text, "unavailable"));
    usb_link_format(40000000, text, sizeof(text)); assert(strstr(text, "40000 Mbps"));
    erase(leaf, "uevent"); erase(leaf, "speed");
    erase(sibling, "uevent"); erase(sibling, "speed");
    erase(hub, "uevent"); erase(hub, "speed");
    erase(controller, "uevent"); erase(controller, "speed");
    assert(remove_dir(leaf) == 0 && remove_dir(sibling) == 0 && remove_dir(hub) == 0);
    assert(remove_dir(controller) == 0 && remove_dir(root) == 0);
    puts("USB leaf selection, hub isolation, unavailable data and speed modes passed.");
    return 0;
}
