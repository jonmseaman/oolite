# yyjson, the JSON and JSON5 reader and JSON writer behind oofnd/PListJSON5.cpp.
# Upstream builds with CMake; this builds its one source file, unmodified, as a
# static library with every feature on (the JSON5 reader flags and the writer
# are compiled in unless a YYJSON_DISABLE_* macro is defined, and none is).
project('yyjson', 'c', version: '0.13.0', license: 'MIT',
    default_options: ['c_std=c99', 'warning_level=2'])

yyjson_lib = static_library('yyjson', 'src/yyjson.c',
    include_directories: include_directories('src'),
    install: false)

yyjson_dep = declare_dependency(
    include_directories: include_directories('src', is_system: true),
    link_with: yyjson_lib)

meson.override_dependency('yyjson', yyjson_dep)
