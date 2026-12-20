# oofnd — the Foundation replacement (docs/architecture.md §3.4).
#
# Header-first C++23: nearly every component is header-only. Consumers write
# #include "oofnd/PList.hpp" and depend on oofnd_dep, which is the include path and the static
# library below. A component that needs a .cpp adds it to that library.
#
# The unit tests are tests/unit/oofnd (meson test --suite oofnd).

oofnd_inc = include_directories('..')
# werror under Clang only: GCC's flow-sensitive diagnostics
# fire inside libstdc++ inlines on correct test code (test_plist.cpp, test_ref.cpp). Under GCC the
# warnings still print; nothing is suppressed.
oofnd_override_options = ['cpp_std=c++23', 'warning_level=2',
    'werror=' + (meson.get_compiler('cpp').get_id() == 'gcc' ? 'false' : 'true')]
# ICU: oo::str::localizedCompare (String.hpp) collates with it, as GNUstep's -localizedCompare:
# does. GNUstep-base already links the same ICU, so the game gains no new DLL.
# icu-uc is named too: String.hpp calls it directly (uloc_getDefault, unorm2_*), and icu-i18n.pc
# lists it only under Requires.private, so a shared link on Linux does not get -licuuc from i18n.
oofnd_icu_dep = [dependency('icu-uc', required: true, include_type: 'system'),
                 dependency('icu-i18n', required: true, include_type: 'system')]
# libcurl: oofnd/Http.hpp fetches http(s) with it on every platform.
oofnd_curl_dep = dependency('libcurl', required: true, include_type: 'system')
# yyjson: oofnd/PListJSON5.cpp reads JSON5 and writes JSON with it. Always the bundled release
# (subprojects/yyjson.wrap), whatever a system has installed.
# No LTO for it or for the library below, as for QuickJS-ng (src/meson/meson.build): GNU ar on
# the Windows CI image archives LTO objects without a symbol index.
oofnd_yyjson_dep = subproject('yyjson',
    default_options: ['default_library=static', 'b_lto=false']).get_variable('yyjson_dep')
# PListJSON5.cpp is the one unit that includes yyjson.h, so nothing that includes oofnd sees it.
oofnd_lib = static_library('oofnd', files('PListJSON5.cpp'),
    include_directories: oofnd_inc,
    dependencies: [oofnd_yyjson_dep],
    override_options: oofnd_override_options + ['b_lto=false'],
    install: false)
oofnd_dep = declare_dependency(include_directories: oofnd_inc, link_with: oofnd_lib,
    dependencies: oofnd_icu_dep + [oofnd_curl_dep])

# oofnd/objc's C++ support, OORaiseException (Exception.cpp) and OOCAssert's failure path (no unit is
# Objective-C). Test consumers: tests/unit/oofnd/test_objc_assert.cpp.
oofnd_objc_dep = declare_dependency(
    include_directories: oofnd_inc,
    sources: files('Exception.cpp', 'objc/OOAssert.cpp'),
)
