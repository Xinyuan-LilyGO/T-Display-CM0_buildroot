# LVGL Phone Gesture

LVGL Phone Gesture is a small Linux evdev daemon for a Weston kiosk based LVGL
launcher. It observes touchscreen events without grabbing the device, detects
a one-finger upward swipe that starts at the bottom edge, and sends HOME to the
launcher over a Unix datagram socket.

It does not depend on lisgd, wtype, libinput, Wayland, EGL, or GTK.

## Runtime behavior

The default control socket is:

    /run/lvgl-phone-launcher/control.sock

Default gesture thresholds:

- Start within the bottom 20 percent of the display
- Move upward at least 12 percent of the display height
- Move horizontally no more than 45 percent of the display width
- Reach the threshold within 2500 milliseconds
- Trigger as soon as the movement crosses the threshold
- Ignore repeated triggers for 500 milliseconds
- Cancel the gesture when a second touch contact appears

The evdev input is opened read-only and EVIOCGRAB is never used. Weston and
applications continue receiving the same touch events.

## Native build and test

    cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
    cmake --build build
    ctest --test-dir build --output-on-failure

Run manually as root:

    ./build/lvgl-phone-gesture --verbose

Use --device /dev/input/eventN when automatic discovery selects the wrong
device. Use --rotation 90, 180, or 270 when the touchscreen coordinate system
does not match the displayed orientation.

## Buildroot

Use this project and the launcher as two BR2_EXTERNAL trees:

    make BR2_EXTERNAL="/path/lv_port_linux/deploy/buildroot:/path/lvgl_phone_gesture/deploy/buildroot" menuconfig

Enable both lvgl-phone-launcher and lvgl-phone-gesture under External options,
then build with the same BR2_EXTERNAL value. The gesture package requires the
systemd init selection and installs an enabled lvgl-phone-gesture.service.

After boot:

    systemctl status lvgl-phone-launcher
    systemctl status lvgl-phone-gesture
    journalctl -u lvgl-phone-gesture

## Options

    --device PATH
    --socket PATH
    --rotation 0|90|180|270
    --edge-percent N
    --distance-percent N
    --max-horizontal-percent N
    --max-duration-ms N
    --verbose
