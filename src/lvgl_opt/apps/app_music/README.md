# Music

A maximized LVGL music player interface for the Linux phone desktop. The
interface automatically switches between portrait and landscape layouts.

## Features

- Maximized Wayland launcher entry that keeps the system status bar visible
- Live portrait/landscape reflow when the display dimensions change
- Local WAV library with an interactive five-track queue
- Play, pause, previous, next, shuffle, and repeat controls
- Selectable playback-capable ALSA outputs detected from `/proc/asound/pcm`
- ALSA-backed playback, seeking, and software volume
- Per-track saved state
- Locally rendered album artwork with per-track colors

Music scans `$HOME/Music` for RIFF/WAVE files and plays up to five valid
16-bit PCM mono or stereo tracks through ALSA. The output menu reads
`/proc/asound/pcm`, keeps only entries that advertise `playback`, and resolves
each card through `/proc/asound/cardN/id`. On the T-Display CM0 this produces
stable `CM0ES8390` and `vc4hdmi` choices instead of load-order-dependent card
numbers. `ALSA Default` is shown only when no playback PCM can be discovered.
GStreamer and FFmpeg are not required.

The bundled `assets/Sunny_Steps.wav` is an original upbeat electronic pop
instrumental at 128 BPM. It is a 30-second, 48 kHz, 16-bit stereo PCM file and
is used automatically when no compatible file is found in the user music
directory. It contains no third-party melody or recording and is dedicated to
the public domain under CC0 1.0; see `assets/SAMPLE_LICENSE.txt`.

The Buildroot SDK must provide the `alsa-lib` development package and
`alsa.pc` for pkg-config.

## Ubuntu cross-build

Use the original Buildroot SDK archive on Ubuntu. Do not copy the expanded SDK
through Windows because executable permissions and library symbolic links may
be lost. Install the host-side tools first:

```sh
sudo apt install cmake ninja-build python3 file
```

After extracting the SDK, relocate it once in its final directory and then run
the build helper from `apps/app_music`:

```sh
cd /absolute/path/to/arm-buildroot-linux-gnueabihf_sdk-buildroot
./relocate-sdk.sh

cd /absolute/path/to/ai_lvgl_opt/apps/app_music
bash build-ubuntu.sh \
  /absolute/path/to/arm-buildroot-linux-gnueabihf_sdk-buildroot
```

The helper sources `environment-setup`, verifies that target ALSA and Wayland
packages are visible, rebuilds `lv_port_linux` for the same SDK, then builds
Music. It removes only `lv_port_linux/build` and `apps/app_music/build` so that
CMake caches from another machine cannot leak into the cross-build.

For a manual build, source the SDK environment and build `lv_port_linux` before
the application:

```sh
source /absolute/path/to/arm-buildroot-linux-gnueabihf_sdk-buildroot/environment-setup
REPO=/absolute/path/to/ai_lvgl_opt
TOOLCHAIN="$REPO/lv_port_linux/cmake/buildroot_cross_compile_setup.cmake"

cmake -S "$REPO/lv_port_linux" -B "$REPO/lv_port_linux/build" -GNinja \
  -DCMAKE_TOOLCHAIN_FILE="$TOOLCHAIN"
cmake --build "$REPO/lv_port_linux/build" --parallel

cmake -S "$REPO/apps/app_music" -B "$REPO/apps/app_music/build" -GNinja \
  -DCMAKE_TOOLCHAIN_FILE="$TOOLCHAIN"
cmake --build "$REPO/apps/app_music/build" --parallel
file "$REPO/apps/app_music/build/app_music"
```

The final command should identify a 32-bit ARM ELF executable. No Ubuntu host
ALSA development package is required; headers and libraries come from the
Buildroot sysroot through its `pkg-config` wrapper.

## Run

Maximized with the system status bar visible (the launcher uses this mode):

```sh
./build/app_music -b WAYLAND -m
```

True fullscreen is still available for manual testing with `-f`; Wayland
compositors normally hide the system status bar in that mode.

Resizable portrait preview:

```sh
./build/app_music -b WAYLAND -W 568 -H 1232
```

Resizable landscape preview:

```sh
./build/app_music -b WAYLAND -W 1232 -H 568
```

Use another library directory:

```sh
MUSIC_LIBRARY_DIR=/media/music ./build/app_music -b WAYLAND -m
```

Unsupported or malformed WAV files are skipped. File names are used as track

`MUSIC_ALSA_DEVICE` can select one of the detected PCM names at startup. If it
does not match a playback entry, the first detected playback device is used.

Install `app_music`, `app-music.desktop`, and the PNG icon through the CMake
install target to make Music appear automatically in the launcher.

## IPK package

The package tree under `packaging/ipk` follows the same layout as Camera.
See `packaging/ipk/README.md` for staging and `opkg-build` commands.
