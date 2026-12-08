#include "music_alsa.h"

#include <alsa/asoundlib.h>
#include <errno.h>
#include <limits.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define PCM_BUFFER_FRAMES 2048

typedef struct {
    unsigned channels;
    unsigned sample_rate;
    unsigned bits_per_sample;
    unsigned block_align;
    long data_offset;
    uint32_t data_size;
    uint64_t total_frames;
} wav_info_t;

struct music_alsa {
    pthread_mutex_t lock;
    pthread_t thread;
    bool thread_joinable;
    bool stop_requested;
    bool paused;
    int64_t seek_frame;
    uint8_t volume;
    uint64_t position_frames;
    uint64_t total_frames;
    unsigned sample_rate;
    music_alsa_state_t state;
    char device[64];
    char path[PATH_MAX];
    char error[160];
};

static uint16_t read_le16(const uint8_t * value)
{
    return (uint16_t)value[0] | ((uint16_t)value[1] << 8);
}

static uint32_t read_le32(const uint8_t * value)
{
    return (uint32_t)value[0] |
           ((uint32_t)value[1] << 8) |
           ((uint32_t)value[2] << 16) |
           ((uint32_t)value[3] << 24);
}

static int read_wav_info(FILE * file, wav_info_t * info, char * error, size_t error_size)
{
    uint8_t header[12];
    bool found_format = false;
    bool found_data = false;

    memset(info, 0, sizeof(*info));
    if(fread(header, 1, sizeof(header), file) != sizeof(header) ||
       memcmp(header, "RIFF", 4) != 0 || memcmp(header + 8, "WAVE", 4) != 0) {
        snprintf(error, error_size, "Not a RIFF/WAVE file");
        return -1;
    }

    while(!found_data) {
        uint8_t chunk_header[8];
        if(fread(chunk_header, 1, sizeof(chunk_header), file) != sizeof(chunk_header)) break;

        uint32_t chunk_size = read_le32(chunk_header + 4);
        long chunk_data = ftell(file);
        if(chunk_data < 0) {
            snprintf(error, error_size, "Could not read WAV position");
            return -1;
        }

        if(memcmp(chunk_header, "fmt ", 4) == 0) {
            uint8_t format[16];
            if(chunk_size < sizeof(format) ||
               fread(format, 1, sizeof(format), file) != sizeof(format)) {
                snprintf(error, error_size, "Invalid WAV format chunk");
                return -1;
            }

            uint16_t audio_format = read_le16(format);
            info->channels = read_le16(format + 2);
            info->sample_rate = read_le32(format + 4);
            info->block_align = read_le16(format + 12);
            info->bits_per_sample = read_le16(format + 14);
            if(audio_format != 1 || info->bits_per_sample != 16 ||
               info->channels < 1 || info->channels > 2 ||
               info->sample_rate == 0 ||
               info->block_align != info->channels * sizeof(int16_t)) {
                snprintf(error, error_size, "WAV must be 16-bit PCM mono or stereo");
                return -1;
            }
            found_format = true;
        }
        else if(memcmp(chunk_header, "data", 4) == 0) {
            info->data_offset = chunk_data;
            info->data_size = chunk_size;
            found_data = true;
            break;
        }

        long next_chunk = chunk_data + (long)chunk_size + (long)(chunk_size & 1U);
        if(fseek(file, next_chunk, SEEK_SET) != 0) {
            snprintf(error, error_size, "Invalid WAV chunk size");
            return -1;
        }
    }

    if(!found_format || !found_data || info->block_align == 0) {
        snprintf(error, error_size, "WAV format or data chunk missing");
        return -1;
    }

    info->total_frames = info->data_size / info->block_align;
    if(fseek(file, info->data_offset, SEEK_SET) != 0) {
        snprintf(error, error_size, "Could not open WAV audio data");
        return -1;
    }
    return 0;
}

static void set_error(music_alsa_t * player, const char * message)
{
    pthread_mutex_lock(&player->lock);
    snprintf(player->error, sizeof(player->error), "%s", message);
    player->state = MUSIC_ALSA_ERROR;
    pthread_mutex_unlock(&player->lock);
}

static void scale_samples(int16_t * samples, size_t sample_count, uint8_t volume)
{
    if(volume >= 100) return;
    for(size_t i = 0; i < sample_count; i++) {
        int32_t scaled = ((int32_t)samples[i] * volume) / 100;
        samples[i] = (int16_t)scaled;
    }
}

static void * playback_thread(void * data)
{
    music_alsa_t * player = data;
    FILE * file = fopen(player->path, "rb");
    snd_pcm_t * pcm = NULL;
    wav_info_t wav;
    char error[160] = "";
    int16_t * buffer = NULL;
    bool natural_end = false;

    if(file == NULL) {
        snprintf(error, sizeof(error), "Could not open file: %s", strerror(errno));
        set_error(player, error);
        return NULL;
    }
    if(read_wav_info(file, &wav, error, sizeof(error)) != 0) {
        fclose(file);
        set_error(player, error);
        return NULL;
    }

    int result = snd_pcm_open(&pcm, player->device, SND_PCM_STREAM_PLAYBACK, 0);
    if(result < 0) {
        snprintf(error, sizeof(error), "ALSA open %s failed: %s",
                 player->device, snd_strerror(result));
        fclose(file);
        set_error(player, error);
        return NULL;
    }

    result = snd_pcm_set_params(pcm, SND_PCM_FORMAT_S16_LE,
                                SND_PCM_ACCESS_RW_INTERLEAVED,
                                wav.channels, wav.sample_rate, 1, 100000);
    if(result < 0) {
        snprintf(error, sizeof(error), "ALSA setup failed: %s", snd_strerror(result));
        snd_pcm_close(pcm);
        fclose(file);
        set_error(player, error);
        return NULL;
    }

    buffer = malloc(PCM_BUFFER_FRAMES * wav.block_align);
    if(buffer == NULL) {
        snd_pcm_close(pcm);
        fclose(file);
        set_error(player, "Not enough memory for PCM buffer");
        return NULL;
    }

    pthread_mutex_lock(&player->lock);
    player->sample_rate = wav.sample_rate;
    player->total_frames = wav.total_frames;
    player->position_frames = 0;
    player->state = player->paused ? MUSIC_ALSA_PAUSED : MUSIC_ALSA_PLAYING;
    pthread_mutex_unlock(&player->lock);

    while(true) {
        bool stop;
        bool paused;
        int64_t seek_frame;
        uint8_t volume;

        pthread_mutex_lock(&player->lock);
        stop = player->stop_requested;
        paused = player->paused;
        seek_frame = player->seek_frame;
        player->seek_frame = -1;
        volume = player->volume;
        pthread_mutex_unlock(&player->lock);

        if(stop) break;

        if(seek_frame >= 0) {
            if((uint64_t)seek_frame > wav.total_frames) seek_frame = (int64_t)wav.total_frames;
            long offset = wav.data_offset + (long)((uint64_t)seek_frame * wav.block_align);
            if(fseek(file, offset, SEEK_SET) == 0) {
                snd_pcm_drop(pcm);
                snd_pcm_prepare(pcm);
                pthread_mutex_lock(&player->lock);
                player->position_frames = (uint64_t)seek_frame;
                pthread_mutex_unlock(&player->lock);
            }
        }

        if(paused) {
            usleep(20000);
            continue;
        }

        size_t frames = fread(buffer, wav.block_align, PCM_BUFFER_FRAMES, file);
        if(frames == 0) {
            natural_end = feof(file) != 0;
            if(!natural_end) set_error(player, "Could not read WAV audio data");
            break;
        }

        scale_samples(buffer, frames * wav.channels, volume);
        size_t written_frames = 0;
        while(written_frames < frames) {
            snd_pcm_sframes_t written = snd_pcm_writei(
                pcm,
                (uint8_t *)buffer + written_frames * wav.block_align,
                frames - written_frames);
            if(written < 0) {
                written = snd_pcm_recover(pcm, (int)written, 1);
                if(written < 0) {
                    snprintf(error, sizeof(error), "ALSA write failed: %s",
                             snd_strerror((int)written));
                    set_error(player, error);
                    goto finished;
                }
                continue;
            }
            written_frames += (size_t)written;
            pthread_mutex_lock(&player->lock);
            player->position_frames += (uint64_t)written;
            pthread_mutex_unlock(&player->lock);
        }
    }

finished:
    if(natural_end) snd_pcm_drain(pcm);
    else snd_pcm_drop(pcm);
    free(buffer);
    snd_pcm_close(pcm);
    fclose(file);

    pthread_mutex_lock(&player->lock);
    if(player->state != MUSIC_ALSA_ERROR) player->state = MUSIC_ALSA_STOPPED;
    pthread_mutex_unlock(&player->lock);
    return NULL;
}

music_alsa_t * music_alsa_create(const char * device_name)
{
    music_alsa_t * player = calloc(1, sizeof(*player));
    if(player == NULL) return NULL;

    pthread_mutex_init(&player->lock, NULL);
    snprintf(player->device, sizeof(player->device), "%s",
             device_name && device_name[0] ? device_name : MUSIC_ALSA_DEFAULT_DEVICE);
    player->volume = 72;
    player->seek_frame = -1;
    player->state = MUSIC_ALSA_STOPPED;
    return player;
}

void music_alsa_stop(music_alsa_t * player)
{
    if(player == NULL) return;

    pthread_mutex_lock(&player->lock);
    bool joinable = player->thread_joinable;
    player->stop_requested = true;
    pthread_t thread = player->thread;
    pthread_mutex_unlock(&player->lock);

    if(joinable) pthread_join(thread, NULL);

    pthread_mutex_lock(&player->lock);
    player->thread_joinable = false;
    player->stop_requested = false;
    player->paused = false;
    player->seek_frame = -1;
    player->position_frames = 0;
    player->state = MUSIC_ALSA_STOPPED;
    pthread_mutex_unlock(&player->lock);
}

void music_alsa_destroy(music_alsa_t * player)
{
    if(player == NULL) return;
    music_alsa_stop(player);
    pthread_mutex_destroy(&player->lock);
    free(player);
}

int music_alsa_play_file(music_alsa_t * player, const char * path)
{
    if(player == NULL || path == NULL || path[0] == '\0') return -1;
    music_alsa_stop(player);

    pthread_mutex_lock(&player->lock);
    snprintf(player->path, sizeof(player->path), "%s", path);
    player->error[0] = '\0';
    player->stop_requested = false;
    player->paused = false;
    player->seek_frame = -1;
    player->position_frames = 0;
    player->state = MUSIC_ALSA_PLAYING;
    pthread_mutex_unlock(&player->lock);

    int result = pthread_create(&player->thread, NULL, playback_thread, player);
    if(result != 0) {
        char error[160];
        snprintf(error, sizeof(error), "Could not start audio thread: %s", strerror(result));
        set_error(player, error);
        return -1;
    }

    pthread_mutex_lock(&player->lock);
    player->thread_joinable = true;
    pthread_mutex_unlock(&player->lock);
    return 0;
}

void music_alsa_set_paused(music_alsa_t * player, bool paused)
{
    if(player == NULL) return;
    pthread_mutex_lock(&player->lock);
    if(player->state == MUSIC_ALSA_PLAYING || player->state == MUSIC_ALSA_PAUSED) {
        player->paused = paused;
        player->state = paused ? MUSIC_ALSA_PAUSED : MUSIC_ALSA_PLAYING;
    }
    pthread_mutex_unlock(&player->lock);
}

void music_alsa_seek_ms(music_alsa_t * player, uint32_t position_ms)
{
    if(player == NULL) return;
    pthread_mutex_lock(&player->lock);
    if(player->sample_rate > 0) {
        player->seek_frame = ((uint64_t)position_ms * player->sample_rate) / 1000;
    }
    pthread_mutex_unlock(&player->lock);
}

void music_alsa_set_volume(music_alsa_t * player, uint8_t volume)
{
    if(player == NULL) return;
    pthread_mutex_lock(&player->lock);
    player->volume = volume > 100 ? 100 : volume;
    pthread_mutex_unlock(&player->lock);
}

music_alsa_state_t music_alsa_get_state(music_alsa_t * player)
{
    if(player == NULL) return MUSIC_ALSA_ERROR;
    pthread_mutex_lock(&player->lock);
    music_alsa_state_t state = player->state;
    pthread_mutex_unlock(&player->lock);
    return state;
}

uint32_t music_alsa_get_position_ms(music_alsa_t * player)
{
    if(player == NULL) return 0;
    pthread_mutex_lock(&player->lock);
    uint32_t position = player->sample_rate == 0 ? 0 :
        (uint32_t)((player->position_frames * 1000) / player->sample_rate);
    pthread_mutex_unlock(&player->lock);
    return position;
}

uint32_t music_alsa_get_duration_ms(music_alsa_t * player)
{
    if(player == NULL) return 0;
    pthread_mutex_lock(&player->lock);
    uint32_t duration = player->sample_rate == 0 ? 0 :
        (uint32_t)((player->total_frames * 1000) / player->sample_rate);
    pthread_mutex_unlock(&player->lock);
    return duration;
}

void music_alsa_get_error(music_alsa_t * player, char * buffer, size_t size)
{
    if(buffer == NULL || size == 0) return;
    buffer[0] = '\0';
    if(player == NULL) return;
    pthread_mutex_lock(&player->lock);
    snprintf(buffer, size, "%s", player->error);
    pthread_mutex_unlock(&player->lock);
}

int music_alsa_probe_wav(const char * path, uint32_t * duration_ms)
{
    if(path == NULL || duration_ms == NULL) return -1;
    FILE * file = fopen(path, "rb");
    if(file == NULL) return -1;

    wav_info_t wav;
    char error[80];
    int result = read_wav_info(file, &wav, error, sizeof(error));
    fclose(file);
    if(result != 0) return -1;

    *duration_ms = wav.sample_rate == 0 ? 0 :
        (uint32_t)((wav.total_frames * 1000) / wav.sample_rate);
    return 0;
}
