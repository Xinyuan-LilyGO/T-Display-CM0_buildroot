# Weston rotate control

This package installs:

- `/usr/lib/weston/rotate-control.so`: Weston runtime rotation module.
- `/usr/bin/weston-rotate`: command-line controller.

Load the module from `weston.ini`:

```ini
[core]
modules=rotate-control.so
```

Change the first enabled output:

```sh
weston-rotate normal
weston-rotate rotate-90
weston-rotate rotate-180
weston-rotate rotate-270
```

Or select an output explicitly:

```sh
weston-rotate DSI-1 rotate-90
```

Numeric and orientation aliases are also accepted:

```sh
weston-rotate 0
weston-rotate 90
weston-rotate portrait
weston-rotate landscape
```

The controller socket is `/run/weston/rotate-control.sock` when
`XDG_RUNTIME_DIR` is not set.
