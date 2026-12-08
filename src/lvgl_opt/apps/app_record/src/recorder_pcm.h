#ifndef RECORDER_PCM_H
#define RECORDER_PCM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

static inline void duplicate_left_capture_channel(int16_t * samples, size_t frames)
{
    /* This board's microphone is on the left ADC. Keep portable, in-phase WAV data. */
    for(size_t frame = 0; frame < frames; frame++)
        samples[frame * 2 + 1] = samples[frame * 2];
}

static inline int16_t recorder_scale_sample(int16_t sample, uint16_t gain, bool invert)
{
    int32_t value = ((int32_t)sample * gain) / 100;
    if(invert) value = -value;
    if(value > INT16_MAX) value = INT16_MAX;
    if(value < INT16_MIN) value = INT16_MIN;
    return (int16_t)value;
}

/* Input has one or two channels. Buffer capacity must be at least frames * 2.
 * Board correction produces stereo even for mono input, before ALSA routing.
 * Reverse traversal permits in-place mono expansion without overwriting input. */
static inline unsigned recorder_prepare_playback(int16_t * samples, size_t frames,
                                                  unsigned input_channels,
                                                  uint16_t gain, bool invert_left)
{
    unsigned output_channels = invert_left ? 2U : input_channels;
    for(size_t frame = frames; frame > 0; frame--) {
        size_t index = frame - 1;
        int16_t left = samples[index * input_channels];
        int16_t right = input_channels == 2 ? samples[index * input_channels + 1] : left;
        samples[index * output_channels] = recorder_scale_sample(left, gain, invert_left);
        if(output_channels == 2)
            samples[index * output_channels + 1] = recorder_scale_sample(right, gain, false);
    }
    return output_channels;
}

#endif
