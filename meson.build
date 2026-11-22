project(
    'oolite',
    ['c', 'cpp'],
    meson_version: '>= 1.4.0',
    # Meson's wraps (QuickJS-ng) live beside the copied third-party code.
    subproject_dir: 'third_party',
    version: run_command(
        'bash',
        files('ShellScripts/common/get_version.sh'),
        meson.project_build_root(),
        check: true,
    ).stdout().strip(),
    default_options: [
        'optimization=0',
        'debug=true',
        'b_ndebug=true',
        # Always use the bundled, patched QuickJS-ng (see third_party/quickjs-ng.wrap):
        # an unpatched system build breaks OXPs that rely on SpiderMonkey behaviour.
        # yyjson is bundled too (third_party/yyjson.wrap), so every platform reads JSON5
        # with the same release. Google Test (third_party/gtest.wrap) is always the pinned
        # one too, never a system package.
        'force_fallback_for=quickjs-ng,yyjson,gtest,gtest_main',
    ],
)

host_os = host_machine.system()
c_family = ['c', 'cpp']
# cl.exe and clang-cl (the Visual Studio toolchains) take MSVC-style flags.
msvc_syntax = meson.get_compiler('cpp').get_argument_syntax() == 'msvc'

version_string = meson.project_version()
cat_cmd = find_program('cat', required: true)
version_file = meson.project_build_root() / '.meson_version'
cat_result = run_command(cat_cmd, version_file, check: true)
version_vars = {}
file_contents = cat_result.stdout().strip()

foreach line : file_contents.split('\n')
    parts = line.split('=')
    key = parts[0].strip()
    value = parts[1].strip('"\' ')
    version_vars += { key : value }
endforeach
# The version, build date and builder go in a generated header (src/Core/OOVersion.h), not on
# every compile line: only the files that print them include it, so a new commit or day
# recompiles those few files and leaves every other object (and its compiler-cache entry) alone.
oo_version_conf = configuration_data()
oo_version_conf.set_quoted('OO_VERSION_FULL', version_string)
oo_version_conf.set_quoted('OO_BUILD_DATE', version_vars.get('app_date'))
oo_version_conf.set_quoted('OO_BUILDER', version_vars.get('builder'))

is_debug = get_option('oo_debug')

if is_debug
    add_project_arguments(
        '-DDEBUG',
        '-DOO_DEBUG',
        language: c_family,
    )
endif
if get_option('dev_release')
    add_project_arguments('-DDEV_RELEASE', language: c_family)
endif
if get_option('oo_check_gl_heavy')
    add_project_arguments('-DOO_CHECK_GL_HEAVY=1', language: c_family)
endif
if get_option('oo_debug_monitor_enabled')
    add_project_arguments('-DOO_DEBUG_MONITOR_ENABLED=1', language: c_family)
endif
if get_option('oo_oxp_verifier_enabled')
    add_project_arguments('-DOO_OXP_VERIFIER_ENABLED=1', language: c_family)
endif
if get_option('oo_localization_tools')
    add_project_arguments('-DOO_LOCALIZATION_TOOLS=1', language: c_family)
endif
if get_option('debug_graphviz')
    add_project_arguments('-DDEBUG_GRAPHVIZ=1', language: c_family)
endif
if get_option('oo_fov_inflight_control_enabled')
    add_project_arguments('-DOO_FOV_INFLIGHT_CONTROL_ENABLED=1', language: c_family)
endif

if get_option('no_shaders')
    add_project_arguments('-DNO_SHADERS=1', language: c_family)
endif

# Clang source-based coverage of this project's code (./mk.sh build coverage; tests/run.sh coverage
# merges and reports it). Project arguments, not c_args: subprojects and meson's own compiler checks
# stay uninstrumented.
if get_option('source_coverage')
    if meson.get_compiler('cpp').get_id() != 'clang'
        error('source_coverage needs Clang (-fprofile-instr-generate -fcoverage-mapping)')
    endif
    add_project_arguments('-fprofile-instr-generate', '-fcoverage-mapping', language: c_family)
    add_project_link_arguments('-fprofile-instr-generate', language: c_family)
endif

# dependencies, compiler/linker flags and build
subdir('src')

if get_option('quickjs_poc')
    subdir('src/Core/Scripting/poc')
endif

# The unit tests are built by every flavour but deployment: they test the live assertion and
# debug paths, which a deployment build (NDEBUG) compiles out, and upstream's CI builds
# `./mk.sh build deployment` (since #756), which builds every default target.
# Elsewhere they are built only when meson test asks for them (unit_tests_by_default), so the
# Linux CI flavours build just the game. Tests written against the Windows toolchain's headers and
# LLP64 types (<process.h>, _putenv_s, <winsock2.h>, long == 32 bits) are left out there: each
# suite's meson.build lists them with the reason.
unit_tests_by_default = host_machine.system() == 'windows'
#
# deployment_unit_tests builds the oofnd suite under the deployment macros as well, in a separate
# non-LTO build directory (meson setup with -Ddeployment_unit_tests=true): OOCAssert compiled out
# under NDEBUG, and with it PlayerEntity's -deferredInit ship set-up, passes every test-flavour
# suite and breaks the shipped game.
if host_machine.system() == 'windows' and not msvc_syntax
    # Tests load the toolchain's libstdc++/libwinpthread, which must win over older copies earlier
    # on PATH (Git for Windows ships mingw64 ones; a missing symbol surfaces as exit 0xc0000139).
    toolchain_bin = import('fs').parent(find_program(meson.get_compiler('cpp').cmd_array()[0]).full_path())
    test_env = environment()
    test_env.prepend('PATH', toolchain_bin)
    add_test_setup('default', env: test_env, is_default: true)
endif

# Every C++ test program is written on Google Test (third_party/gtest.wrap). It is fetched and
# built only where tests are: a deployment build without deployment_unit_tests never needs it.
oo_tests_built = get_option('dev_release') or get_option('deployment_unit_tests')
if oo_tests_built
    # Static, so a test program needs no DLL beside it on Windows.
    gtest_dep = dependency('gtest', main: false, default_options: ['default_library=static'])
    # Google Test's own main, for every test program without one.
    gtest_main_dep = dependency('gtest_main', default_options: ['default_library=static'])
endif

# Not built by cl.exe: the test files use GNU extensions it lacks (#if inside a macro's arguments in
# test_thread.cpp, for one), and test files are not edited for a toolchain. clang-cl builds them.
unit_tests_toolchain = meson.get_compiler('cpp').get_id() != 'msvc'
if (get_option('dev_release') or get_option('deployment_unit_tests')) and unit_tests_toolchain
    # Unit tests that need no game build (meson test --suite oofnd).
    subdir('tests/unit/oofnd')
endif

# Not under the MSVC ABI (cl.exe or clang-cl): several suites link game objects beside stand-in
# classes (UniverseStandIn.h, ...), which works where a class's vtable is emitted only with its key
# function (Itanium ABI) and fails where every constructing unit emits it (lld-link: undefined
# PlayerEntity::... virtuals in core_test_OOJSPlayer and 14 others).
if get_option('dev_release') and not msvc_syntax
    # Unit tests of converted game classes, linked from the game's own objects (meson test --suite core).
    subdir('tests/unit/core')
endif

# The interface layer's view-models and classic views (meson test --suite ui): src/UI's own
# sources with fakes for the game, so every platform builds them.
if oo_tests_built
    subdir('tests/unit/ui')
endif

# The C++ half of the component tier (meson test --suite component): headless programs that
# start the real game. Built on every platform, by every flavour but deployment, like the unit
# tests (the Flatpak leg builds a test-flavour tree of its own to run them). Not under the Visual
# Studio toolchains: like the unit tests, these files use GNU extensions and are not edited for a
# toolchain, and no Visual Studio build has run them.
if get_option('dev_release') and not msvc_syntax
    subdir('tests/component')
endif

# tools/icosmesh generates src/Core/OOPlanetData.{cpp,h}. Plain C++, so on every platform.
subdir('tools/icosmesh')

# tools/plist2json5 converts property lists to JSON5 and checks the result. Plain C++, every platform.
subdir('tools/plist2json5')

# Source checks (meson test --suite headers).
if get_option('dev_release')
    # Debug-monitor code is guarded by OO_DEBUG_MONITOR_ENABLED, not NDEBUG: the deployment flavour
    # defines both, and no test flavour notices a guard left on NDEBUG.
    test('debug_monitor_guards', find_program('python3'),
        args: [files('tests/check_debug_monitor_guards.py')], suite: 'headers')
endif
