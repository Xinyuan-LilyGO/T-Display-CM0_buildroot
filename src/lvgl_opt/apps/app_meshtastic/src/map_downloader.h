#ifndef MESHTASTIC_MAP_DOWNLOADER_H
#define MESHTASTIC_MAP_DOWNLOADER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    bool active;
    bool cancelling;
    bool error;
    unsigned total;
    unsigned completed;
    unsigned downloaded;
    unsigned cached;
    unsigned failed;
    uint64_t bytes;
    unsigned elapsed_seconds;
    unsigned remaining_seconds; /* Estimate; zero until enough progress exists. */
    double bytes_per_second;
    char message[192];
} mesh_map_download_snapshot_t;

typedef struct mesh_map_downloader mesh_map_downloader_t;

typedef struct {
    double latitude, longitude;
    unsigned zoom, scope;
} mesh_map_view_t;

/* Remember the map between launches; legacy caches can supply an initial view. */
bool mesh_map_view_load(const char * root, mesh_map_view_t * view);
bool mesh_map_view_save(const char * root, const mesh_map_view_t * view);
bool mesh_map_view_discover(const char * root, mesh_map_view_t * view);

mesh_map_downloader_t * mesh_map_downloader_create(void);
void mesh_map_downloader_destroy(mesh_map_downloader_t * downloader);
bool mesh_map_downloader_start(mesh_map_downloader_t * downloader,
                               const char * root,
                               const char * tile_server,
                               unsigned min_zoom,
                               unsigned max_zoom,
                               double west,
                               double south,
                               double east,
                               double north);
void mesh_map_downloader_cancel(mesh_map_downloader_t * downloader);
void mesh_map_downloader_snapshot(mesh_map_downloader_t * downloader,
                                  mesh_map_download_snapshot_t * snapshot);

#ifdef __cplusplus
}
#endif

#endif
