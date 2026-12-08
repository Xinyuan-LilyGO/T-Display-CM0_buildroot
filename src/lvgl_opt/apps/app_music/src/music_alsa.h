#ifndef MUSIC_ALSA_H
#define MUSIC_ALSA_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct music_alsa music_alsa_t;

#define MUSIC_ALSA_DEFAULT_DEVICE "plughw:1,0"

typedef enum {
    MUSIC_ALSA_STOPPED = 0,
    MUSIC_ALSA_PLAYING,
    MUSIC_ALSA_PAUSED,
    MUSIC_ALSA_ERROR
} music_alsa_state_t;

music_alsa_t * music_alsa_create(const char * device_name);
void music_alsa_destroy(music_alsa_t * player);

int music_alsa_play_file(music_alsa_t * player, const char * path);
void music_alsa_stop(music_alsa_t * player);
void music_alsa_set_paused(music_alsa_t * player, bool paused);
void music_alsa_seek_ms(music_alsa_t * player, uint32_t position_ms);
void music_alsa_set_volume(music_alsa_t * player, uint8_t volume);

music_alsa_state_t music_alsa_get_state(music_alsa_t * player);
uint32_t music_alsa_get_position_ms(music_alsa_t * player);
uint32_t music_alsa_get_duration_ms(music_alsa_t * player);
void music_alsa_get_error(music_alsa_t * player, char * buffer, size_t size);

int music_alsa_probe_wav(const char * path, uint32_t * duration_ms);

#ifdef __cplusplus
}
#endif

#endif /* MUSIC_ALSA_H */
