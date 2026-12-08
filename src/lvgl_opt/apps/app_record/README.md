# Recorder

A responsive LVGL microphone recorder for the Linux phone desktop.

## Features

- Single-MIC capture at 48 kHz, 16-bit, saved as dual-mono stereo WAV
- Valid WAV files finalized when recording stops
- Pause and resume without adding silence
- Explicit ES8389 capture startup and transient EIO recovery
- Live microphone level and waveform display
- Local recording library with playback and two-tap deletion
- Separate microphone and playback selectors, filtered by ALSA PCM capability
- Portrait and landscape layouts
- Maximized launcher mode that leaves the system status bar visible

The board has one microphone input wired to the left ADC channel. Recorder
copies that input to both WAV channels before writing, so headphones receive
the same mono microphone signal on the left and right sides. This is dual-mono,
not a true stereo recording.

Recordings are stored in `$HOME/Recordings`. Set `RECORDER_LIBRARY_DIR` to use
another directory. The default capture and playback device is
`plughw:CARD=CM0ES8390,DEV=0`, selected by the stable ES8390 card name rather
than the changeable `card 0` number. HDMI is not used by default.
Override it with `RECORDER_CAPTURE_DEVICE` and `RECORDER_PLAYBACK_DEVICE`.
The app does not modify the global ALSA mixer volume, so using Recorder does
not change the volume of Music or other applications. Playback uses the
system's current `DACL`/`DACR` settings.
Recorder playback also applies a local software gain of 200% by default,
without changing the system mixer. Override it with
`RECORDER_PLAYBACK_GAIN=50..800` when launching the app.
While recording, Recorder sets the ES8389 capture controls `ADCL PGA` and
`ADCR PGA` to `6` (+18 dB), then restores their previous values when recording
stops. Override this temporary MIC gain with `RECORDER_CAPTURE_GAIN=0..14`.

## Build and run

Build `lv_port_linux` first, then configure this directory with the same
toolchain used by the other applications:

```sh
cmake -S apps/app_record -B apps/app_record/build -GNinja
cmake --build apps/app_record/build --parallel
./apps/app_record/build/app_record -b WAYLAND -m
```

The target sysroot must provide `alsa-lib`, Wayland, pthreads, and their
pkg-config metadata.

The desktop entry uses `-m` (maximized), not `-f` (true fullscreen), so
the compositor's system status bar remains visible.
