project(
  'weston-idle-power',
  'c',
  version: '1.0.0',
  default_options: ['c_std=c11', 'warning_level=2'],
)

libweston = dependency('libweston-15')
wayland_server = dependency('wayland-server')

shared_module(
  'idle-power',
  'idle-power-module.c',
  dependencies: [libweston, wayland_server],
  name_prefix: '',
  install: true,
  install_dir: join_paths(get_option('libdir'), 'weston'),
)

