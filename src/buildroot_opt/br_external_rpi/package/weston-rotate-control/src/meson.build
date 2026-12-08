project(
  'weston-rotate-control',
  'c',
  version: '1.0.0',
  default_options: ['c_std=c11', 'warning_level=2'],
)

libweston = dependency('libweston-15')
wayland_server = dependency('wayland-server')

shared_module(
  'rotate-control',
  'rotate-control-module.c',
  dependencies: [libweston, wayland_server],
  name_prefix: '',
  install: true,
  install_dir: join_paths(get_option('libdir'), 'weston'),
)

executable(
  'weston-rotate',
  'weston-rotate.c',
  install: true,
  install_dir: get_option('bindir'),
)
