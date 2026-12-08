#ifndef RECORDER_AUDIO_H
#define RECORDER_AUDIO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define RECORDER_AUDIO_DEFAULT_DEVICE "plughw:CARD=CM0ES8390,DEV=0"

typedef struct recorder_audio recorder_audio_t;

typedef enum {
    RECORDER_AUDIO_IDLE = 0,
    RECORDER_AUDIO_RECORDING,
    RECORDER_AUDIO_RECORD_PAUSED,
    RECORDER_AUDIO_PLAYING,
    RECORDER_AUDIO_PLAY_PAUSED,
    RECORDER_AUDIO_ERROR
} recorder_audio_state_t;

recorder_audio_t * recorder_audio_create(const char * capture_device,
                                         const char * playback_device);
void recorder_audio_destroy(recorder_audio_t * audio);
int recorder_audio_set_devices(recorder_audio_t * audio,
                               const char * capture_device,
                               const char * playback_device);
void recorder_audio_set_playback_gain(recorder_audio_t * audio, uint16_t percent);
void recorder_audio_set_capture_gain(recorder_audio_t * audio, uint8_t steps);

int recorder_audio_start_recording(recorder_audio_t * audio, const char * path);
int recorder_audio_start_playback(recorder_audio_t * audio, const char * path);
void recorder_audio_set_paused(recorder_audio_t * audio, bool paused);
void recorder_audio_stop(recorder_audio_t * audio);

recorder_audio_state_t recorder_audio_get_state(recorder_audio_t * audio);
uint32_t recorder_audio_get_elapsed_ms(recorder_audio_t * audio);
uint8_t recorder_audio_get_peak(recorder_audio_t * audio);
void recorder_audio_get_error(recorder_audio_t * audio, char * buffer, size_t size);

int recorder_audio_probe_wav(const char * path, uint32_t * duration_ms);

#ifdef __cplusplus
}
#endif

#endif /* RECORDER_AUDIO_H */
