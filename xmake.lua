-- FO4 Touch Boy: touchscreen support for Fallout 4 menus (Steam Deck first), Fallout 4 1.11.240
-- CommonLibF4 is cloned into lib/commonlibf4 by .github/workflows/build.yml
includes("lib/commonlibf4")

set_project("FO4TouchBoy")
-- REL::Version requires the numeric core; CI verifies it against src/Version.h.
set_version("1.0.0")
set_languages("c++23")
add_rules("mode.debug", "mode.releasedbg")
set_defaultmode("releasedbg")

target("FO4TouchBoy")
    add_rules("commonlibf4.plugin", {
        name = "FO4TouchBoy",
        author = "killeplays",
        description = "Touchscreen support for Pip-Boy, terminals, barter, containers and other menus"
    })
    add_files("src/main.cpp", "src/Config.cpp", "src/TouchInput.cpp", "src/Menus.cpp", "src/Bridge.cpp", "src/InputBlock.cpp", "src/ScreenMap.cpp", "src/RuntimePicker.cpp", "src/LegacyScreenMap.cpp", "src/Pad.cpp", "src/NativePreviewProbe.cpp", "src/NativePreviewCompositor.cpp")
    add_headerfiles("src/*.h")
    add_syslinks("user32")
    add_installfiles("bridge/TouchBoyBridge.swf", { prefixdir = "Interface" })
    add_installfiles("res/FO4TouchBoy.ini", { prefixdir = "F4SE/Plugins" })

-- Pure C++ gesture logic, no game or CommonLibF4 dependency.
target("gesture_tests")
    set_kind("binary")
    set_default(false)
    add_files("tests/test_gestures.cpp")
    add_includedirs("src")

-- Compile and validate two-color output in CI using the Windows WARP software device.
target("preview_shader_tests")
    set_kind("binary")
    set_default(false)
    add_files("tests/test_preview_shader.cpp")
    add_includedirs("src")
    add_syslinks("d3dcompiler", "d3d11")
