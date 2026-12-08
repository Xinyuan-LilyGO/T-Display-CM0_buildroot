#include "recorder_audio.h"
#include "recorder_pcm.h"

#include <alsa/asoundlib.h>
#include <alsa/mixer.h>
#include <errno.h>
#include <limits.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define RECORD_SAMPLE_RATE 48000U
#define RECORD_CHANNELS 2U
#define PCM_BUFFER_FRAMES 1024U
#define CAPTURE_LATENCY_US 500000U
#define CAPTURE_STARTUP_DELAY_US 120000U
#define CAPTURE_EIO_RETRIES 3
#define DEFAULT_PLAYBACK_GAIN_PERCENT 200U
#define DEFAULT_CAPTURE_GAIN_STEPS 6U

typedef struct {
    unsigned channels;
    unsigned sample_rate;
    unsigned block_align;
    long data_offset;
    uint32_t data_size;
    uint64_t total_frames;
} wav_info_t;

struct recorder_audio {
    pthread_mutex_t lock;
    pthread_t thread;
    bool thread_joinable;
    bool stop_requested;
    bool paused;
    uint64_t position_frames;
    unsigned sample_rate;
    uint8_t peak;
    uint16_t playback_gain_percent;
    uint8_t capture_gain_steps;
    bool capture_gain_saved;
    long saved_adcl_gain;
    long saved_adcr_gain;
    char saved_capture_device[64];
    recorder_audio_state_t state;
    char capture_device[64];
    char playback_device[64];
    char path[PATH_MAX];
    char error[192];
};

static uint16_t read_le16(const uint8_t * value)
{
    return (uint16_t)value[0] | ((uint16_t)value[1] << 8);
}

static uint32_t read_le32(const uint8_t * value)
{
    return (uint32_t)value[0] | ((uint32_t)value[1] << 8) |
           ((uint32_t)value[2] << 16) | ((uint32_t)value[3] << 24);
}

static void write_le16(uint8_t * value, uint16_t number)
{
    value[0] = (uint8_t)(number & 0xffU);
    value[1] = (uint8_t)((number >> 8) & 0xffU);
}

static void write_le32(uint8_t * value, uint32_t number)
{
    value[0] = (uint8_t)(number & 0xffU);
    value[1] = (uint8_t)((number >> 8) & 0xffU);
    value[2] = (uint8_t)((number >> 16) & 0xffU);
    value[3] = (uint8_t)((number >> 24) & 0xffU);
}

static int write_wav_header(FILE * file, uint32_t data_size, unsigned channels,
                            unsigned sample_rate)
{
    uint8_t header[44] = {0};
    unsigned block_align = channels * sizeof(int16_t);

    memcpy(header, "RIFF", 4);
    write_le32(header + 4, 36U + data_size);
    memcpy(header + 8, "WAVEfmt ", 8);
    write_le32(header + 16, 16);
    write_le16(header + 20, 1);
    write_le16(header + 22, (uint16_t)channels);
    write_le32(header + 24, sample_rate);
    write_le32(header + 28, sample_rate * block_align);
    write_le16(header + 32, (uint16_t)block_align);
    write_le16(header + 34, 16);
    memcpy(header + 36, "data", 4);
    write_le32(header + 40, data_size);

    if(fseek(file, 0, SEEK_SET) != 0) return -1;
    return fwrite(header, 1, sizeof(header), file) == sizeof(header) ? 0 : -1;
}

static int read_wav_info(FILE * file, wav_info_t * info)
{
    uint8_t header[12];
    bool found_format = false;
    bool found_data = false;

    memset(info, 0, sizeof(*info));
    if(fread(header, 1, sizeof(header), file) != sizeof(header) ||
       memcmp(header, "RIFF", 4) != 0 || memcmp(header + 8, "WAVE", 4) != 0) {
        return -1;
    }

    while(!found_data) {
        uint8_t chunk_header[8];
        if(fread(chunk_header, 1, sizeof(chunk_header), file) != sizeof(chunk_header)) break;
        uint32_t chunk_size = read_le32(chunk_header + 4);
        long chunk_data = ftell(file);
        if(chunk_data < 0) return -1;

        if(memcmp(chunk_header, "fmt ", 4) == 0) {
            uint8_t format[16];
            if(chunk_size < sizeof(format) ||
               fread(format, 1, sizeof(format), file) != sizeof(format)) return -1;
            uint16_t audio_format = read_le16(format);
            info->channels = read_le16(format + 2);
            info->sample_rate = read_le32(format + 4);
            info->block_align = read_le16(format + 12);
            unsigned bits = read_le16(format + 14);
            if(audio_format != 1 || bits != 16 || info->channels < 1 ||
               info->channels > 2 || info->sample_rate == 0 ||
               info->block_align != info->channels * sizeof(int16_t)) return -1;
            found_format = true;
        }
        else if(memcmp(chunk_header, "data", 4) == 0) {
            info->data_offset = chunk_data;
            info->data_size = chunk_size;
            found_data = true;
            break;
        }

        long next = chunk_data + (long)chunk_size + (long)(chunk_size & 1U);
        if(fseek(file, next, SEEK_SET) != 0) return -1;
    }

    if(!found_format || !found_data || info->block_align == 0) return -1;
    info->total_frames = info->data_size / info->block_align;
    return fseek(file, info->data_offset, SEEK_SET);
}

static void set_error(recorder_audio_t * audio, const char * message)
{
    pthread_mutex_lock(&audio->lock);
    snprintf(audio->error, sizeof(audio->error), "%s", message);
    audio->state = RECORDER_AUDIO_ERROR;
    pthread_mutex_unlock(&audio->lock);
}

static void update_capture_stats(recorder_audio_t * audio, const int16_t * samples,
                                 size_t count, size_t frames)
{
    int32_t peak = 0;
    for(size_t i = 0; i < count; i++) {
        int32_t value = samples[i];
        if(value < 0) value = -value;
        if(value > peak) peak = value;
    }

    pthread_mutex_lock(&audio->lock);
    audio->position_frames += frames;
    audio->peak = (uint8_t)((peak * 100) / 32767);
    pthread_mutex_unlock(&audio->lock);
}

static bool playback_needs_left_inversion(snd_pcm_t * pcm)
{
    const char * configured = getenv("RECORDER_PLAYBACK_INVERT_LEFT");
    if(configured != NULL && configured[0] != '\0') {
        if(strcmp(configured, "0") == 0) return false;
        if(strcmp(configured, "1") == 0) return true;
        fprintf(stderr, "Recorder: RECORDER_PLAYBACK_INVERT_LEFT must be 0 or 1; using card detection\n");
    }

    /* Match the opened PCM's card, including numeric device names and aliases.
     * This board uses LOUTN (pin 12) and ROUTP (pin 11). Do not invert HDMI/USB. */
    snd_pcm_info_t * info;
    snd_pcm_info_alloca(&info);
    if(snd_pcm_info(pcm, info) < 0) return false;
    int card = snd_pcm_info_get_card(info);
    if(card < 0) return false;
    char control_device[32];
    snprintf(control_device, sizeof(control_device), "hw:%d", card);
    snd_ctl_t * control = NULL;
    if(snd_ctl_open(&control, control_device, 0) < 0) return false;
    snd_ctl_card_info_t * card_info;
    snd_ctl_card_info_alloca(&card_info);
    int result = snd_ctl_card_info(control, card_info);
    bool invert = result >= 0 &&
                  strcmp(snd_ctl_card_info_get_id(card_info), "CM0ES8390") == 0;
    snd_ctl_close(control);
    return invert;
}

static int open_mixer_for_pcm(const char * pcm_device, snd_mixer_t ** mixer_out)
{
    char mixer_device[96];
    const char * device = pcm_device;
    if(strncmp(device, "plughw:", 7) == 0) device += 7;
    int written = snprintf(mixer_device, sizeof(mixer_device), "hw:%s", device);
    if(written < 0 || (size_t)written >= sizeof(mixer_device)) return -1;
    char * comma = strchr(mixer_device, ',');
    if(comma != NULL) *comma = '\0';

    snd_mixer_t * mixer = NULL;
    if(snd_mixer_open(&mixer, 0) < 0) return -1;
    int result = snd_mixer_attach(mixer, mixer_device);
    if(result >= 0) result = snd_mixer_selem_register(mixer, NULL, NULL);
    if(result >= 0) result = snd_mixer_load(mixer);
    if(result < 0) {
        snd_mixer_close(mixer);
        return -1;
    }
    *mixer_out = mixer;
    return 0;
}

static snd_mixer_elem_t * find_mixer_control(snd_mixer_t * mixer, const char * name)
{
    snd_mixer_selem_id_t * id;
    snd_mixer_selem_id_alloca(&id);
    snd_mixer_selem_id_set_name(id, name);
    return snd_mixer_find_selem(mixer, id);
}

static void apply_capture_gain(recorder_audio_t * audio)
{
    char capture_device[sizeof(audio->capture_device)];
    uint8_t steps;
    pthread_mutex_lock(&audio->lock);
    snprintf(capture_device, sizeof(capture_device), "%s", audio->capture_device);
    steps = audio->capture_gain_steps;
    pthread_mutex_unlock(&audio->lock);

    snd_mixer_t * mixer = NULL;
    if(open_mixer_for_pcm(capture_device, &mixer) != 0) return;
    snd_mixer_elem_t * left = find_mixer_control(mixer, "ADCL PGA");
    snd_mixer_elem_t * right = find_mixer_control(mixer, "ADCR PGA");
    long left_value = 0;
    long right_value = 0;
    bool saved = false;
    if(left != NULL && right != NULL &&
       snd_mixer_selem_get_capture_volume(left, SND_MIXER_SCHN_MONO, &left_value) >= 0 &&
       snd_mixer_selem_get_capture_volume(right, SND_MIXER_SCHN_MONO, &right_value) >= 0) {
        saved = snd_mixer_selem_set_capture_volume_all(left, steps) >= 0;
        if(saved && snd_mixer_selem_set_capture_volume_all(right, steps) < 0) {
            snd_mixer_selem_set_capture_volume_all(left, left_value);
            saved = false;
        }
    }
    snd_mixer_close(mixer);
    if(saved) {
        pthread_mutex_lock(&audio->lock);
        audio->saved_adcl_gain = left_value;
        audio->saved_adcr_gain = right_value;
        snprintf(audio->saved_capture_device, sizeof(audio->saved_capture_device), "%s",
                 capture_device);
        audio->capture_gain_saved = true;
        pthread_mutex_unlock(&audio->lock);
    }
}

static void restore_capture_gain(recorder_audio_t * audio)
{
    char capture_device[sizeof(audio->saved_capture_device)];
    long left_value;
    long right_value;
    pthread_mutex_lock(&audio->lock);
    if(!audio->capture_gain_saved) {
        pthread_mutex_unlock(&audio->lock);
        return;
    }
    snprintf(capture_device, sizeof(capture_device), "%s", audio->saved_capture_device);
    left_value = audio->saved_adcl_gain;
    right_value = audio->saved_adcr_gain;
    pthread_mutex_unlock(&audio->lock);

    snd_mixer_t * mixer = NULL;
    if(open_mixer_for_pcm(capture_device, &mixer) != 0) return;
    snd_mixer_elem_t * left = find_mixer_control(mixer, "ADCL PGA");
    snd_mixer_elem_t * right = find_mixer_control(mixer, "ADCR PGA");
    bool restored = left != NULL && right != NULL &&
                    snd_mixer_selem_set_capture_volume_all(left, left_value) >= 0 &&
                    snd_mixer_selem_set_capture_volume_all(right, right_value) >= 0;
    snd_mixer_close(mixer);
    if(restored) {
        pthread_mutex_lock(&audio->lock);
        audio->capture_gain_saved = false;
        pthread_mutex_unlock(&audio->lock);
    }
}

static int start_capture_pcm(snd_pcm_t * pcm)
{
    int result = snd_pcm_prepare(pcm);
    if(result < 0) return result;
    result = snd_pcm_start(pcm);
    if(result < 0) return result;
    usleep(CAPTURE_STARTUP_DELAY_US);
    return 0;
}

static void * capture_thread(void * context)
{
    recorder_audio_t * audio = context;
    snd_pcm_t * pcm = NULL;
    FILE * file = NULL;
    int16_t * buffer = NULL;
    uint64_t data_bytes = 0;
    char message[192];

    file = fopen(audio->path, "wb+");
    if(file == NULL) {
        snprintf(message, sizeof(message), "Cannot create recording: %s", strerror(errno));
        set_error(audio, message);
        return NULL;
    }
    if(write_wav_header(file, 0, RECORD_CHANNELS, RECORD_SAMPLE_RATE) != 0) {
        fclose(file);
        set_error(audio, "Cannot write WAV header");
        return NULL;
    }

    int result = snd_pcm_open(&pcm, audio->capture_device, SND_PCM_STREAM_CAPTURE, 0);
    if(result < 0) {
        snprintf(message, sizeof(message), "Microphone open failed: %s", snd_strerror(result));
        fclose(file);
        unlink(audio->path);
        set_error(audio, message);
        return NULL;
    }

    result = snd_pcm_set_params(pcm, SND_PCM_FORMAT_S16_LE,
                                SND_PCM_ACCESS_RW_INTERLEAVED,
                                RECORD_CHANNELS, RECORD_SAMPLE_RATE, 1,
                                CAPTURE_LATENCY_US);
    if(result < 0) {
        snprintf(message, sizeof(message), "Microphone setup failed: %s", snd_strerror(result));
        snd_pcm_close(pcm);
        fclose(file);
        unlink(audio->path);
        set_error(audio, message);
        return NULL;
    }

    result = start_capture_pcm(pcm);
    if(result < 0) {
        snprintf(message, sizeof(message), "Microphone start failed: %s",
                 snd_strerror(result));
        snd_pcm_close(pcm);
        fclose(file);
        unlink(audio->path);
        set_error(audio, message);
        return NULL;
    }

    buffer = malloc(PCM_BUFFER_FRAMES * RECORD_CHANNELS * sizeof(int16_t));
    if(buffer == NULL) {
        snd_pcm_close(pcm);
        fclose(file);
        unlink(audio->path);
        set_error(audio, "Not enough memory for recording");
        return NULL;
    }

    bool was_paused = false;
    int eio_retries = 0;
    while(true) {
        pthread_mutex_lock(&audio->lock);
        bool stop = audio->stop_requested;
        bool paused = audio->paused;
        pthread_mutex_unlock(&audio->lock);
        if(stop) break;

        if(paused) {
            if(!was_paused) snd_pcm_drop(pcm);
            was_paused = true;
            pthread_mutex_lock(&audio->lock);
            audio->peak = 0;
            pthread_mutex_unlock(&audio->lock);
            usleep(20000);
            continue;
        }
        if(was_paused) {
            result = start_capture_pcm(pcm);
            if(result < 0) {
                snprintf(message, sizeof(message), "Microphone resume failed: %s",
                         snd_strerror(result));
                set_error(audio, message);
                break;
            }
            was_paused = false;
        }

        snd_pcm_sframes_t frames = snd_pcm_readi(pcm, buffer, PCM_BUFFER_FRAMES);
        if(frames < 0) {
            if(frames == -EIO && eio_retries < CAPTURE_EIO_RETRIES) {
                eio_retries++;
                result = start_capture_pcm(pcm);
                if(result >= 0) continue;
            }
            frames = snd_pcm_recover(pcm, (int)frames, 1);
            if(frames < 0) {
                snprintf(message, sizeof(message), "Microphone read failed: %s",
                         snd_strerror((int)frames));
                set_error(audio, message);
                break;
            }
            continue;
        }
        eio_retries = 0;

        duplicate_left_capture_channel(buffer, (size_t)frames);
        size_t bytes = (size_t)frames * RECORD_CHANNELS * sizeof(int16_t);
        if(fwrite(buffer, 1, bytes, file) != bytes) {
            set_error(audio, "Storage write failed");
            break;
        }
        data_bytes += bytes;
        update_capture_stats(audio, buffer, (size_t)frames * RECORD_CHANNELS,
                             (size_t)frames);
    }

    snd_pcm_drop(pcm);
    snd_pcm_close(pcm);
    free(buffer);
    if(data_bytes > UINT32_MAX) data_bytes = UINT32_MAX;
    if(write_wav_header(file, (uint32_t)data_bytes, RECORD_CHANNELS,
                        RECORD_SAMPLE_RATE) != 0) {
        set_error(audio, "Cannot finalize WAV file");
    }
    fflush(file);
    fclose(file);

    if(data_bytes == 0 && recorder_audio_get_state(audio) == RECORDER_AUDIO_ERROR)
        unlink(audio->path);

    pthread_mutex_lock(&audio->lock);
    if(audio->state != RECORDER_AUDIO_ERROR) audio->state = RECORDER_AUDIO_IDLE;
    audio->peak = 0;
    pthread_mutex_unlock(&audio->lock);
    return NULL;
}

static void * playback_thread(void * context)
{
    recorder_audio_t * audio = context;
    FILE * file = fopen(audio->path, "rb");
    snd_pcm_t * pcm = NULL;
    int16_t * buffer = NULL;
    wav_info_t wav;
    char message[192];

    if(file == NULL || read_wav_info(file, &wav) != 0) {
        if(file != NULL) fclose(file);
        set_error(audio, "Recording is not a supported WAV file");
        return NULL;
    }

    int result = snd_pcm_open(&pcm, audio->playback_device, SND_PCM_STREAM_PLAYBACK, 0);
    if(result < 0) {
        snprintf(message, sizeof(message), "Speaker open failed: %s", snd_strerror(result));
        fclose(file);
        set_error(audio, message);
        return NULL;
    }
    bool invert_left = playback_needs_left_inversion(pcm);
    unsigned output_channels = invert_left ? 2U : wav.channels;
    unsigned output_block_align = output_channels * sizeof(int16_t);
    fprintf(stderr, "Recorder: playback %s, left polarity compensation %s\n",
            audio->playback_device, invert_left ? "on" : "off");
    result = snd_pcm_set_params(pcm, SND_PCM_FORMAT_S16_LE,
                                SND_PCM_ACCESS_RW_INTERLEAVED,
                                output_channels, wav.sample_rate, 1, 100000);
    if(result < 0) {
        snprintf(message, sizeof(message), "Speaker setup failed: %s", snd_strerror(result));
        snd_pcm_close(pcm);
        fclose(file);
        set_error(audio, message);
        return NULL;
    }

    buffer = malloc(PCM_BUFFER_FRAMES * 2U * sizeof(int16_t));
    if(buffer == NULL) {
        snd_pcm_close(pcm);
        fclose(file);
        set_error(audio, "Not enough memory for playback");
        return NULL;
    }

    pthread_mutex_lock(&audio->lock);
    audio->sample_rate = wav.sample_rate;
    pthread_mutex_unlock(&audio->lock);

    bool natural_end = false;
    while(true) {
        pthread_mutex_lock(&audio->lock);
        bool stop = audio->stop_requested;
        bool paused = audio->paused;
        pthread_mutex_unlock(&audio->lock);
        if(stop) break;
        if(paused) {
            usleep(20000);
            continue;
        }

        size_t frames = fread(buffer, wav.block_align, PCM_BUFFER_FRAMES, file);
        if(frames == 0) {
            natural_end = feof(file) != 0;
            if(!natural_end) set_error(audio, "Cannot read recording");
            break;
        }

        pthread_mutex_lock(&audio->lock);
        uint16_t playback_gain = audio->playback_gain_percent;
        pthread_mutex_unlock(&audio->lock);
        recorder_prepare_playback(buffer, frames, wav.channels, playback_gain, invert_left);

        size_t offset = 0;
        while(offset < frames) {
            snd_pcm_sframes_t written = snd_pcm_writei(
                pcm, (uint8_t *)buffer + offset * output_block_align, frames - offset);
            if(written < 0) {
                written = snd_pcm_recover(pcm, (int)written, 1);
                if(written < 0) {
                    snprintf(message, sizeof(message), "Speaker write failed: %s",
                             snd_strerror((int)written));
                    set_error(audio, message);
                    goto playback_finished;
                }
                continue;
            }
            offset += (size_t)written;
            pthread_mutex_lock(&audio->lock);
            audio->position_frames += (uint64_t)written;
            pthread_mutex_unlock(&audio->lock);
        }
    }

playback_finished:
    if(natural_end) snd_pcm_drain(pcm);
    else snd_pcm_drop(pcm);
    free(buffer);
    snd_pcm_close(pcm);
    fclose(file);

    pthread_mutex_lock(&audio->lock);
    if(audio->state != RECORDER_AUDIO_ERROR) audio->state = RECORDER_AUDIO_IDLE;
    pthread_mutex_unlock(&audio->lock);
    return NULL;
}

recorder_audio_t * recorder_audio_create(const char * capture_device,
                                         const char * playback_device)
{
    recorder_audio_t * audio = calloc(1, sizeof(*audio));
    if(audio == NULL) return NULL;
    pthread_mutex_init(&audio->lock, NULL);
    snprintf(audio->capture_device, sizeof(audio->capture_device), "%s",
             capture_device && capture_device[0] ? capture_device :
             RECORDER_AUDIO_DEFAULT_DEVICE);
    snprintf(audio->playback_device, sizeof(audio->playback_device), "%s",
             playback_device && playback_device[0] ? playback_device :
             RECORDER_AUDIO_DEFAULT_DEVICE);
    audio->state = RECORDER_AUDIO_IDLE;
    audio->playback_gain_percent = DEFAULT_PLAYBACK_GAIN_PERCENT;
    audio->capture_gain_steps = DEFAULT_CAPTURE_GAIN_STEPS;
    return audio;
}

static int start_thread(recorder_audio_t * audio, const char * path,
                        recorder_audio_state_t state, void * (*entry)(void *))
{
    if(audio == NULL || path == NULL || path[0] == '\0') return -1;

    pthread_mutex_lock(&audio->lock);
    snprintf(audio->path, sizeof(audio->path), "%s", path);
    audio->error[0] = '\0';
    audio->stop_requested = false;
    audio->paused = false;
    audio->position_frames = 0;
    audio->sample_rate = state == RECORDER_AUDIO_RECORDING ? RECORD_SAMPLE_RATE : 0;
    audio->peak = 0;
    audio->state = state;
    pthread_mutex_unlock(&audio->lock);

    int result = pthread_create(&audio->thread, NULL, entry, audio);
    if(result != 0) {
        char message[192];
        snprintf(message, sizeof(message), "Cannot start audio thread: %s", strerror(result));
        set_error(audio, message);
        return -1;
    }
    pthread_mutex_lock(&audio->lock);
    audio->thread_joinable = true;
    pthread_mutex_unlock(&audio->lock);
    return 0;
}

int recorder_audio_start_recording(recorder_audio_t * audio, const char * path)
{
    if(audio == NULL || path == NULL || path[0] == '\0') return -1;
    recorder_audio_stop(audio);
    apply_capture_gain(audio);
    int result = start_thread(audio, path, RECORDER_AUDIO_RECORDING, capture_thread);
    if(result != 0) restore_capture_gain(audio);
    return result;
}

int recorder_audio_start_playback(recorder_audio_t * audio, const char * path)
{
    if(audio == NULL || path == NULL || path[0] == '\0') return -1;
    recorder_audio_stop(audio);
    return start_thread(audio, path, RECORDER_AUDIO_PLAYING, playback_thread);
}

void recorder_audio_set_playback_gain(recorder_audio_t * audio, uint16_t percent)
{
    if(audio == NULL) return;
    if(percent < 50) percent = 50;
    if(percent > 800) percent = 800;
    pthread_mutex_lock(&audio->lock);
    audio->playback_gain_percent = percent;
    pthread_mutex_unlock(&audio->lock);
}

void recorder_audio_set_capture_gain(recorder_audio_t * audio, uint8_t steps)
{
    if(audio == NULL) return;
    if(steps > 14U) steps = 14U;
    pthread_mutex_lock(&audio->lock);
    audio->capture_gain_steps = steps;
    pthread_mutex_unlock(&audio->lock);
}

void recorder_audio_set_paused(recorder_audio_t * audio, bool paused)
{
    if(audio == NULL) return;
    pthread_mutex_lock(&audio->lock);
    if(audio->state == RECORDER_AUDIO_RECORDING ||
       audio->state == RECORDER_AUDIO_RECORD_PAUSED) {
        audio->paused = paused;
        audio->state = paused ? RECORDER_AUDIO_RECORD_PAUSED : RECORDER_AUDIO_RECORDING;
    }
    else if(audio->state == RECORDER_AUDIO_PLAYING ||
            audio->state == RECORDER_AUDIO_PLAY_PAUSED) {
        audio->paused = paused;
        audio->state = paused ? RECORDER_AUDIO_PLAY_PAUSED : RECORDER_AUDIO_PLAYING;
    }
    pthread_mutex_unlock(&audio->lock);
}

void recorder_audio_stop(recorder_audio_t * audio)
{
    if(audio == NULL) return;
    pthread_mutex_lock(&audio->lock);
    bool joinable = audio->thread_joinable;
    audio->stop_requested = true;
    pthread_t thread = audio->thread;
    pthread_mutex_unlock(&audio->lock);

    if(joinable) pthread_join(thread, NULL);

    pthread_mutex_lock(&audio->lock);
    audio->thread_joinable = false;
    audio->stop_requested = false;
    audio->paused = false;
    audio->position_frames = 0;
    audio->peak = 0;
    if(audio->state != RECORDER_AUDIO_ERROR) audio->state = RECORDER_AUDIO_IDLE;
    pthread_mutex_unlock(&audio->lock);
    restore_capture_gain(audio);
}

void recorder_audio_destroy(recorder_audio_t * audio)
{
    if(audio == NULL) return;
    recorder_audio_stop(audio);
    pthread_mutex_destroy(&audio->lock);
    free(audio);
}

int recorder_audio_set_devices(recorder_audio_t * audio,
                               const char * capture_device,
                               const char * playback_device)
{
    if(audio == NULL || capture_device == NULL || capture_device[0] == '\0' ||
       playback_device == NULL || playback_device[0] == '\0') return -1;
    pthread_mutex_lock(&audio->lock);
    if(audio->thread_joinable ||
       (audio->state != RECORDER_AUDIO_IDLE && audio->state != RECORDER_AUDIO_ERROR)) {
        pthread_mutex_unlock(&audio->lock);
        return -1;
    }
    snprintf(audio->capture_device, sizeof(audio->capture_device), "%s",
             capture_device);
    snprintf(audio->playback_device, sizeof(audio->playback_device), "%s",
             playback_device);
    audio->error[0] = '\0';
    audio->state = RECORDER_AUDIO_IDLE;
    pthread_mutex_unlock(&audio->lock);
    return 0;
}


recorder_audio_state_t recorder_audio_get_state(recorder_audio_t * audio)
{
    if(audio == NULL) return RECORDER_AUDIO_ERROR;
    pthread_mutex_lock(&audio->lock);
    recorder_audio_state_t state = audio->state;
    pthread_mutex_unlock(&audio->lock);
    return state;
}

uint32_t recorder_audio_get_elapsed_ms(recorder_audio_t * audio)
{
    if(audio == NULL) return 0;
    pthread_mutex_lock(&audio->lock);
    uint32_t elapsed = audio->sample_rate == 0 ? 0 :
        (uint32_t)((audio->position_frames * 1000U) / audio->sample_rate);
    pthread_mutex_unlock(&audio->lock);
    return elapsed;
}

uint8_t recorder_audio_get_peak(recorder_audio_t * audio)
{
    if(audio == NULL) return 0;
    pthread_mutex_lock(&audio->lock);
    uint8_t peak = audio->peak;
    pthread_mutex_unlock(&audio->lock);
    return peak;
}

void recorder_audio_get_error(recorder_audio_t * audio, char * buffer, size_t size)
{
    if(buffer == NULL || size == 0) return;
    buffer[0] = '\0';
    if(audio == NULL) return;
    pthread_mutex_lock(&audio->lock);
    snprintf(buffer, size, "%s", audio->error);
    pthread_mutex_unlock(&audio->lock);
}

int recorder_audio_probe_wav(const char * path, uint32_t * duration_ms)
{
    if(path == NULL || duration_ms == NULL) return -1;
    FILE * file = fopen(path, "rb");
    if(file == NULL) return -1;
    wav_info_t wav;
    int result = read_wav_info(file, &wav);
    fclose(file);
    if(result != 0) return -1;
    *duration_ms = (uint32_t)((wav.total_frames * 1000U) / wav.sample_rate);
    return 0;
}
