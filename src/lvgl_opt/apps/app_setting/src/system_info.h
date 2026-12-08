#ifndef SYSTEM_INFO_H
#define SYSTEM_INFO_H

typedef struct {
    char model[128];
    char os_name[128];
    char os_version[128];
    char kernel[128];
    char hostname[128];
    char architecture[64];
    char wired_interface[64];
    char wired_mac[32];
} settings_system_info_t;

void settings_system_info_read(settings_system_info_t * info);
void settings_system_info_refresh_network(settings_system_info_t * info);

#endif /* SYSTEM_INFO_H */
