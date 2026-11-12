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
# warnings still print; nothing is suppressed. The Visual Studio toolchains (cl.exe, clang-cl) are
# treated like GCC: the Microsoft CRT deprecates standard C calls (sscanf, _wfopen; C4996 and
# -Wdeprecated-declarations), and those warnings print rather than fail the build.
oofnd_override_options = ['cpp_std=c++23', 'warning_level=2',
    'werror=' + (meson.get_compiler('cpp').get_id() == 'clang' ? 'true' : 'false')]
# ICU: oo::str::localizedCompare (String.hpp) collates with it, as GNUstep's -localizedCompare:
# does. GNUstep-base already links the same ICU, so the game gains no new DLL.
# icu-uc is named too: String.hpp calls it directly (uloc_getDefault, unorm2_*), and icu-i18n.pc
# lists it only under Requires.private, so a shared link on Linux does not get -licuuc from i18n.
oofnd_icu_dep = [dependency('icu-uc', required: true, include_type: 'system'),
                 dependency('icu-i18n', required: true, include_type: 'system')]
# libcurl: oofnd/Http.hpp fetches http(s) with it on every platform.
oofnd_curl_dep = dependency('libcurl', required: true, include_type: 'system')
# yyjson: oofnd/PListJSON5.cpp reads JSON5 and writes JSON with it. Always the bundled release
# (third_party/yyjson.wrap), whatever a system has installed.
# No LTO for it, as for QuickJS-ng (src/meson/meson.build): GNU ar on the Windows CI image
# archives LTO objects without a symbol index.
oofnd_yyjson_dep = subproject('yyjson',
    default_options: ['default_library=static', 'b_lto=false']).get_variable('yyjson_dep')
# PListJSON5.cpp is the one unit that includes yyjson.h, so nothing that includes oofnd sees it.
# It is compiled into each consumer, not archived: the release build's LTO flags are project
# arguments, which a static library here could not opt out of.
oofnd_dep = declare_dependency(include_directories: oofnd_inc,
    sources: files('PListJSON5.cpp'),
    dependencies: oofnd_icu_dep + [oofnd_curl_dep, oofnd_yyjson_dep])

# oofnd/objc's C++ support, OORaiseException (Exception.cpp) and OOCAssert's failure path (no unit is
# Objective-C). Test consumers: tests/unit/oofnd/test_objc_assert.cpp.
oofnd_objc_dep = declare_dependency(
    include_directories: oofnd_inc,
    sources: files('Exception.cpp', 'objc/Assert.cpp'),
)
