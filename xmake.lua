set_project("lethe")
set_version("0.1.0", {build = "%Y%m%d"})
set_xmakever("2.9.0")

add_rules("mode.debug", "mode.release", "mode.releasedbg")
add_rules("plugin.compile_commands.autoupdate", {outputdir = "build"})

set_defaultmode("release")
set_languages("c++23")
set_toolchains("clang")
set_config("qt_sdkver", "6.0.0")

option("native_arch")
    set_default(true)
    set_showmenu(true)
    set_description("Optimize code generation for the host CPU (-march=native -mtune=native)")
option_end()

option("thin_lto")
    set_default(true)
    set_showmenu(true)
    set_description("Enable LLVM ThinLTO in release builds")
option_end()

option("build_tests")
    set_default(true)
    set_showmenu(true)
    set_description("Build unit, integration, and QML smoke test suites")
option_end()

option("sanitizers")
    set_default(false)
    set_showmenu(true)
    set_description("Enable ASan/UBSan in debug builds")
option_end()

add_requires("pkgconfig::libsodium", {alias = "libsodium"})
add_requires("pkgconfig::zlib", {alias = "zlib"})
add_requires("pkgconfig::libqrencode", {alias = "qrencode"})
add_requires("pkgconfig::zxing", {alias = "zxing"})

if has_config("build_tests") then
    add_requires("pkgconfig::gtest", {alias = "gtest"})
    add_requires("pkgconfig::gtest_main", {alias = "gtest_main"})
end

add_defines("LETHE_VERSION_STR=\"0.1.0\"", "QT_NO_CAST_FROM_ASCII", "QT_NO_CAST_TO_ASCII")

add_cxxflags("-Wall", "-Wextra", "-Wpedantic", "-Wno-unused-parameter", {tools = {"clang", "gcc"}})

option("use_mold")
    set_default(true)
    set_showmenu(true)
    set_description("Link using mold when available on the host")
option_end()

if has_config("use_mold") then
    add_ldflags("-fuse-ld=mold", {force = true})
end

if is_mode("release") then
    set_optimize("fastest")
    set_symbols("none")
    set_strip("all")
    add_defines("NDEBUG", "QT_NO_DEBUG_OUTPUT")
    add_cxxflags(
        "-O3",
        "-ffunction-sections",
        "-fdata-sections",
        "-fomit-frame-pointer",
        "-fstrict-aliasing",
        "-fno-plt",
        "-fvisibility=hidden",
        "-fvisibility-inlines-hidden",
        {force = true}
    )
    add_ldflags(
        "-Wl,--gc-sections",
        "-Wl,--icf=all",
        "-Wl,--as-needed",
        "-Wl,-O2",
        "-Wl,--hash-style=gnu",
        {force = true}
    )
    if has_config("native_arch") then
        add_cxxflags("-march=native", "-mtune=native", {force = true})
    end
    if has_config("thin_lto") then
        add_cxxflags("-flto=thin", {force = true})
        add_ldflags("-flto=thin", {force = true})
    end
elseif is_mode("releasedbg") then
    set_optimize("fastest")
    set_symbols("debug")
    add_cxxflags("-O3", "-ffunction-sections", "-fdata-sections", {force = true})
    add_ldflags("-Wl,--gc-sections", "-Wl,--as-needed", {force = true})
elseif is_mode("debug") then
    set_optimize("none")
    set_symbols("debug")
    if has_config("sanitizers") then
        add_cxxflags("-fsanitize=address,undefined", "-fno-omit-frame-pointer", {force = true})
        add_ldflags("-fsanitize=address,undefined", {force = true})
    end
end

rule("lethe.lrelease")
    before_build(function (target)
        import("lib.detect.find_file")
        local qt = target:data("qt")
        local search_dirs = {}
        if qt and qt.bindir_host then table.insert(search_dirs, qt.bindir_host) end
        if qt and qt.bindir then table.insert(search_dirs, qt.bindir) end
        if qt and qt.libexecdir then table.insert(search_dirs, qt.libexecdir) end
        table.insert(search_dirs, "/usr/lib/qt6/bin")
        table.insert(search_dirs, "/usr/bin")
        local lrelease = find_file("lrelease", search_dirs)
        assert(lrelease, "Qt6 lrelease not found")
        local tsfile = path.join(os.projectdir(), "client/translations/lethe_ru.ts")
        local outdir = path.join(os.projectdir(), "client/ui/resources/i18n")
        os.mkdir(outdir)
        local outfile = path.join(outdir, "lethe_ru.qm")
        if os.isfile(tsfile) and (not os.isfile(outfile) or os.mtime(tsfile) > os.mtime(outfile)) then
            local tmpfile = outfile .. "." .. target:name() .. ".tmp"
            os.vrunv(lrelease, {tsfile, "-qm", tmpfile})
            os.mv(tmpfile, outfile)
        end
    end)
rule_end()

target("lethe_common")
    add_rules("qt.static")
    add_frameworks("QtCore", "QtNetwork")
    add_packages("libsodium", "zlib", {public = true})
    add_includedirs(".", {public = true})
    add_files("common/**.cpp", "common/logging/logger.h")
    add_headerfiles("common/**.h")
target_end()

target("lethe_daemon_core")
    add_rules("qt.static")
    add_deps("lethe_common")
    add_frameworks("QtCore", "QtNetwork", "QtDBus")
    add_includedirs(".", {public = true})
    add_files(
        "daemon/core/**.cpp",
        "daemon/backend/**.cpp",
        "daemon/network/**.cpp",
        "daemon/ipc/**.cpp",
        "daemon/core/**.h",
        "daemon/backend/**.h",
        "daemon/network/**.h",
        "daemon/ipc/**.h"
    )
    add_headerfiles("daemon/**.h")
target_end()

target("lethed")
    add_rules("qt.console")
    add_deps("lethe_daemon_core")
    add_frameworks("QtCore", "QtNetwork", "QtDBus")
    add_includedirs(".")
    add_files("daemon/main.cpp")
target_end()

target("lethe_client_core")
    add_rules("qt.static")
    add_deps("lethe_common")
    add_frameworks("QtCore", "QtGui", "QtNetwork", "QtConcurrent")
    add_packages("qrencode", "zxing", {public = true})
    add_includedirs(".", {public = true})
    add_files(
        "client/core/**.cpp",
        "client/core/**.h"
    )
    add_headerfiles("client/core/**.h")
target_end()

target("lethe")
    add_rules("qt.quickapp", "lethe.lrelease")
    add_deps("lethe_client_core", "lethe_daemon_core")
    add_frameworks(
        "QtCore",
        "QtGui",
        "QtWidgets",
        "QtQuick",
        "QtQml",
        "QtQuickControls2",
        "QtNetwork",
        "QtSvg",
        "QtConcurrent",
        "QtDBus"
    )
    add_includedirs(".")
    add_files(
        "client/main.cpp",
        "client/app/**.cpp",
        "client/app/**.h",
        "client/ui/controllers/**.cpp",
        "client/ui/controllers/**.h",
        "client/ui/models/**.cpp",
        "client/ui/models/**.h",
        "client/ui/resources/lethe.qrc"
    )
target_end()

target("lethe-ctl")
    add_rules("qt.console")
    add_deps("lethe_common", "lethe_client_core")
    add_frameworks("QtCore", "QtGui", "QtNetwork")
    add_includedirs(".")
    add_files("cli/main.cpp")
target_end()

if has_config("build_tests") then
    target("lethe_unit_tests")
        set_default(false)
        add_rules("qt.console")
        add_deps("lethe_common", "lethe_daemon_core", "lethe_client_core")
        add_frameworks("QtCore", "QtGui", "QtNetwork", "QtDBus", "QtConcurrent")
        add_packages("gtest", "gtest_main")
        add_includedirs(".")
        add_files(
            "tests/test_awg_protocol.cpp",
            "tests/test_vpn_uri.cpp",
            "tests/test_crypto_vault.cpp",
            "tests/test_network_cidr.cpp",
            "tests/test_uapi_codec.cpp",
            "tests/test_ipc_daemon.cpp",
            "tests/test_qr_codec.cpp"
        )
        add_tests("unit")
    target_end()

    target("lethe_qml_tests")
        set_default(false)
        add_rules("qt.quickapp", "lethe.lrelease")
        add_deps("lethe_client_core", "lethe_daemon_core")
        add_frameworks(
            "QtCore",
            "QtGui",
            "QtWidgets",
            "QtQuick",
            "QtQml",
            "QtQuickControls2",
            "QtNetwork",
            "QtSvg",
            "QtConcurrent",
            "QtDBus",
            "QtTest"
        )
        add_includedirs(".")
        add_files(
            "tests/test_qml_smoke.cpp",
            "tests/test_qml_smoke.h",
            "client/ui/controllers/**.cpp",
            "client/ui/controllers/**.h",
            "client/ui/models/**.cpp",
            "client/ui/models/**.h",
            "client/ui/resources/lethe.qrc"
        )
        add_tests("qml", {runargs = {"-platform", "offscreen"}})
    target_end()
end
