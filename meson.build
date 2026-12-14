project('raylet', 'c',
  version: '0.1.0',
  default_options: ['warning_level=2', 'c_std=c11'])

deps = [
  dependency('gtk4'),
  dependency('libadwaita-1'),
  dependency('json-glib-1.0'),
  dependency('libsoup-3.0'),
]

executable('raylet',
  ['src/main.c', 'src/parser.c'],
  dependencies: deps,
  install: true)
