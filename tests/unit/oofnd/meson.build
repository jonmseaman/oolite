# oofnd unit tests: meson test -C build/meson_<type> --suite oofnd
#
# One executable per test_*.cpp, plain C++20 on Google Test with its own main (gtest_main). Add a new test
# file's name here as well: a test_*.cpp missing from this list is not built.

oofnd_tests = [
    'test_expected',
    'test_exception_std',
    'test_FormatEquivalence',
    'test_std_differences',
    'test_ref',
    'test_weakset',
    'test_data',
    'test_filesystem',
    'test_resourcepaths',
    'test_cocoa_macros',
    'test_notification',
    'test_date',
    'test_process',
    'test_thread',
    'test_defaults',
    'test_defaults_json',
    'test_foundation_types',
    'test_string',
    'test_string_compare',
    'test_localized_compare',
    'test_string_sweep',
    'test_string_path_extension',
    'test_string_format_runtime',
    'test_encoding',
    'test_scanner',
    'test_unicode_file',
    'test_unicode_file_decode',
    'test_log',
    'test_logfile',
    'test_tcp_stream_format',
]

# Left out off Windows: each test assumes the Windows toolchain, so it doesn't build or pass elsewhere.
oofnd_windows_only = {
    'test_foundation_types': 'static_asserts LLP64 (long is long long)',
    'test_string': 'its version table was captured from gnustep-base on Windows (LLP64 clamps)',
    'test_plist_get': 'its table was captured from gnustep-base on Windows (32-bit unsigned long)',
    'test_resourcepaths': 'simulates Windows paths, whose backslashes only a Windows std::filesystem splits',
    'test_defaults': 'simulates Windows paths, whose backslashes only a Windows std::filesystem splits',
}

foreach t : oofnd_tests
    if host_machine.system() != 'windows' and t in oofnd_windows_only
        continue
    endif
    exe = executable(
        'oofnd_' + t,
        t + '.cpp',
        dependencies: [oofnd_dep, gtest_main_dep],
        override_options: oofnd_override_options,
        install: false,
        build_by_default: unit_tests_by_default,
    )
    test(t, exe, suite: 'oofnd', timeout: 60, protocol: 'gtest')
endforeach

# oofnd/Http.hpp uses libcurl (through oofnd_dep); the test's loopback server uses winsock on Windows.
# The same library is named in the test's "// oofnd-link-windows:" line.
oofnd_http_link_args = host_machine.system() == 'windows' ? ['-lws2_32'] : []
test('test_http',
    executable(
        'oofnd_test_http',
        'test_http.cpp',
        dependencies: [oofnd_dep, gtest_main_dep],
        link_args: oofnd_http_link_args,
        override_options: oofnd_override_options,
        install: false,
        build_by_default: unit_tests_by_default,
    ),
    suite: 'oofnd',
    timeout: 60,
    protocol: 'gtest',
)

# The PList component (value type, old-style and XML parsers, writers) is also its own suite:
# meson test -C build/meson_<type> --suite oofnd-plist
oofnd_plist_tests = [
    'test_plist',
    'test_plist_oldstyle_strings',
    'test_plist_oldstyle_structures',
    'test_plist_writers',
    'test_plist_xml',
    'test_plist_json5',
    'test_plist_json5_differences',
    'test_plist_get',
    'test_plist_carrier',
    'test_plist_game_tuples',
    'test_plist_description',
    'test_plist_hdr_brightness_index',
]
foreach name, reason : oofnd_windows_only
    assert(name in oofnd_tests or name in oofnd_plist_tests, name + ' in oofnd_windows_only is not a test here')
endforeach

foreach t : oofnd_plist_tests
    if host_machine.system() != 'windows' and t in oofnd_windows_only
        continue
    endif
    exe = executable(
        'oofnd_' + t,
        t + '.cpp',
        dependencies: [oofnd_dep, gtest_main_dep],
        override_options: oofnd_override_options,
        install: false,
        build_by_default: unit_tests_by_default,
    )
    test(t, exe, suite: ['oofnd', 'oofnd-plist'], timeout: 60, protocol: 'gtest')
endforeach

# The bundled yyjson (third_party/yyjson.wrap) is the release the wrap names.
test('test_yyjson_available',
    executable(
        'oofnd_test_yyjson_available',
        'test_yyjson_available.cpp',
        dependencies: [oofnd_dep, oofnd_yyjson_dep, gtest_main_dep],
        override_options: oofnd_override_options,
        install: false,
    ),
    suite: ['oofnd', 'oofnd-plist'],
    timeout: 60,
    protocol: 'gtest',
)

# Tests of what is left of the Foundation-free floor (oofnd/objc), linking neither libobjc2 nor
# gnustep-base, which the executables' import tables show.
oofnd_objc_tests = [
    'test_objc_assert',
    'test_objc_assert_ndebug', # OOAssert.h under the deployment flavour's NDEBUG
]

foreach t : oofnd_objc_tests
    # test_objc_assert refuses NDEBUG by design (#error); test_objc_assert_ndebug is its NDEBUG twin
    # and is built in every flavour.
    if t == 'test_objc_assert' and get_option('b_ndebug') != 'false'
        continue
    endif
    exe = executable(
        'oofnd_' + t,
        t + '.cpp',
        dependencies: [oofnd_objc_dep, gtest_main_dep],
        override_options: oofnd_override_options,
        install: false,
        build_by_default: unit_tests_by_default,
    )
    test(t, exe, suite: 'oofnd', timeout: 60, protocol: 'gtest')
endforeach
