cmake_minimum_required(VERSION 3.21)
# An absolute g++.exe path finds the driver but not the DLLs used by cc1plus
# under lib/gcc. Cover configure-time compiler probes, including try_compile.
if(CMAKE_HOST_WIN32 AND IS_ABSOLUTE "${CMAKE_CXX_COMPILER}" AND
   CMAKE_CXX_COMPILER MATCHES "g[+][+]([.]exe)?$")
    get_filename_component(wpe_driver_dir "${CMAKE_CXX_COMPILER}" DIRECTORY)
    set(ENV{PATH} "${wpe_driver_dir};$ENV{PATH}")
endif()
project(WallpaperCustomEditor VERSION 0.20.3 LANGUAGES CXX C)

# A later Ninja invocation can have a different PATH. Apply this only to
# toolchain subprocesses, preserving existing launchers and the user's PATH.
if(CMAKE_HOST_WIN32 AND MINGW AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU"
   AND CMAKE_VERSION VERSION_GREATER_EQUAL 3.25)
    get_filename_component(wpe_driver_dir "${CMAKE_CXX_COMPILER}" DIRECTORY)
    set(wpe_gcc_env "${CMAKE_COMMAND}" -E env --modify "PATH=path_list_prepend:${wpe_driver_dir}")
    list(PREPEND CMAKE_C_COMPILER_LAUNCHER ${wpe_gcc_env})
    list(PREPEND CMAKE_CXX_COMPILER_LAUNCHER ${wpe_gcc_env})
    list(PREPEND CMAKE_CXX_LINKER_LAUNCHER ${wpe_gcc_env})
    # CMake's autogen command starts both g++ (moc_predefs.h) and moc.exe
    # outside the compiler launcher. Apply the same PATH to this directory.
    get_property(wpe_custom_launcher DIRECTORY PROPERTY RULE_LAUNCH_CUSTOM)
    set_property(DIRECTORY PROPERTY RULE_LAUNCH_CUSTOM
        "\"${CMAKE_COMMAND}\" -E env --modify \"PATH=path_list_prepend:${wpe_driver_dir}\" ${wpe_custom_launcher}")
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(MSVC)
    add_compile_options(/utf-8)
endif()

find_package(Qt6 6.5 REQUIRED COMPONENTS Core Gui Widgets)
find_package(lz4 CONFIG REQUIRED)
set(WPE_FFMPEG "" CACHE FILEPATH "Optional standalone FFmpeg executable for embedded video frames")
get_filename_component(qt_prefix "${Qt6Core_DIR}/../../.." ABSOLUTE)
add_custom_target(wpe_media)
option(WPE_NATIVE_CAPTURE "Build the Windows Graphics Capture reader (requires Visual Studio and Windows SDK)" ${WIN32})
if(WIN32 AND WPE_NATIVE_CAPTURE)
    find_package(Python3 3.10 REQUIRED COMPONENTS Interpreter)
    set(reader "${CMAKE_CURRENT_BINARY_DIR}/wpe-capture.exe")
    add_custom_command(OUTPUT "${reader}"
        COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/tools/build_capture.py" --output "${reader}"
        DEPENDS tools/build_capture.py src/native/capture.cpp
        VERBATIM)
    add_custom_target(wpe_capture DEPENDS "${reader}")
    add_dependencies(wpe_media wpe_capture)
    install(PROGRAMS "${reader}" DESTINATION .)
endif()
function(wpe_media_file path folder name)
    if(NOT EXISTS "${path}")
        message(FATAL_ERROR "Missing runtime file: ${path}")
    endif()
    add_custom_command(TARGET wpe_media POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:wpe-tools>/${folder}"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${path}" "$<TARGET_FILE_DIR:wpe-tools>/${folder}/${name}"
        VERBATIM)
    install(PROGRAMS "${path}" DESTINATION "${folder}" RENAME "${name}")
endfunction()
if(WPE_FFMPEG)
    wpe_media_file("${WPE_FFMPEG}" . "ffmpeg${CMAKE_EXECUTABLE_SUFFIX}")
    install(FILES docs/ffmpeg-notice.md DESTINATION licenses/ffmpeg)
    if(EXISTS "${qt_prefix}/share/licenses/qt6-base/GPL-3.0-only.txt")
        install(FILES "${qt_prefix}/share/licenses/qt6-base/GPL-3.0-only.txt" DESTINATION licenses/ffmpeg)
    endif()
endif()
if(WIN32 AND MINGW)
    wpe_media_file("${qt_prefix}/share/qt6/plugins/imageformats/qjpeg.dll" imageformats qjpeg.dll)
    wpe_media_file("${qt_prefix}/share/qt6/plugins/imageformats/qgif.dll" imageformats qgif.dll)
    wpe_media_file("${qt_prefix}/bin/libjpeg-8.dll" . libjpeg-8.dll)
    wpe_media_file("${qt_prefix}/share/qt6/plugins/platforms/qwindows.dll" platforms qwindows.dll)
    wpe_media_file("${qt_prefix}/share/qt6/plugins/platforms/qoffscreen.dll" platforms qoffscreen.dll)
endif()
if(WIN32 AND MINGW)
    # First builds can spend several seconds scanning dependencies under
    # the post-link lock. Put LZ4 beside consumers before an exe appears.
    add_custom_target(wpe_lz4_runtime
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:LZ4::lz4_shared>"
            "$<TARGET_FILE_DIR:wpe-tools>/"
        VERBATIM)
endif()
function(wpe_deploy_runtime target)
    if(WIN32)
        if(TARGET wpe_lz4_runtime AND NOT target STREQUAL "wpe-pkg" AND NOT target STREQUAL "tst_pkg")
            add_dependencies(${target} wpe_lz4_runtime)
        endif()
        get_filename_component(compiler_bin "${CMAKE_CXX_COMPILER}" DIRECTORY)
        set_property(TARGET ${target} APPEND PROPERTY LINK_DEPENDS
            "${CMAKE_CURRENT_SOURCE_DIR}/cmake/CopyRuntime.cmake")
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND ${CMAKE_COMMAND}
                "-Dexecutable=$<TARGET_FILE:${target}>"
                "-Dqt_bin=$<TARGET_FILE_DIR:Qt6::Core>"
                "-Dcompiler_bin=${compiler_bin}"
                "-Dobjdump=${CMAKE_OBJDUMP}"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/CopyRuntime.cmake"
            VERBATIM)
    endif()
endfunction()

add_library(wpe_pkg STATIC src/pkg/archive.cpp)
target_include_directories(wpe_pkg PUBLIC src)
target_link_libraries(wpe_pkg PUBLIC Qt6::Core)

include(cmake/SceneSyntax.cmake)
add_library(wpe_scene STATIC src/scene/document.cpp src/scene/journal.cpp src/scene/recovery.cpp src/scene/properties.cpp src/scene/conditions.cpp src/scene/definitions.cpp src/scene/bindings.cpp
    src/scene/curves.cpp src/scene/timeline.cpp src/scene/camerapath.cpp src/scene/particles.cpp src/scene/particlefields.cpp src/scene/audio.cpp src/scene/audiosource.cpp
    src/scene/rigformat.cpp src/scene/rig.cpp src/scene/rigedit.cpp src/scene/rigbuild.cpp
    src/scene/syntax.cpp src/scene/scripts.cpp src/scene/scriptsymbols.cpp src/scene/layers.cpp src/scene/jsonedit.cpp src/scene/resources.cpp src/scene/assets.cpp
    src/scene/authoring.cpp src/scene/typography.cpp src/scene/design.cpp src/scene/effects.cpp src/scene/effectroutes.cpp src/scene/effectlibrary.cpp src/scene/effectprogram.cpp src/scene/components.cpp src/scene/stack.cpp)
target_link_libraries(wpe_scene PUBLIC wpe_pkg Qt6::Gui PRIVATE LZ4::lz4_shared wpe_syntax)

add_library(wpe_texture STATIC src/texture/texture.cpp src/texture/blocks.cpp src/texture/video.cpp)
target_link_libraries(wpe_texture PUBLIC wpe_pkg Qt6::Gui PRIVATE LZ4::lz4_shared)
target_link_libraries(wpe_scene PRIVATE wpe_texture)
add_library(wpe_preview STATIC src/project/movie.cpp src/project/backup.cpp src/project/wallpaper.cpp src/project/web.cpp src/project/websyntax.cpp src/project/webcheck.cpp src/preview/preview.cpp src/preview/media.cpp src/preview/projection.cpp src/preview/layout.cpp src/preview/blend.cpp src/preview/livepick.cpp src/preview/posematch.cpp src/preview/guides.cpp src/preview/mask.cpp src/native/preview.cpp src/native/shaderdiagnostics.cpp src/native/watch.cpp src/native/seek.cpp src/native/spectrum.cpp)
target_link_libraries(wpe_preview PUBLIC wpe_scene wpe_texture PRIVATE wpe_syntax)
if(WIN32)
    target_link_libraries(wpe_preview PRIVATE user32 dwmapi)
endif()

add_executable(wpe-pkg src/cli/main.cpp)
target_link_libraries(wpe-pkg PRIVATE wpe_pkg)
wpe_deploy_runtime(wpe-pkg)
add_executable(wpe-tools src/tools/main.cpp src/tools/tools.cpp src/tools/mcp.cpp src/tools/interaction.cpp)
target_compile_definitions(wpe-tools PRIVATE WPE_VERSION="${PROJECT_VERSION}")
target_link_libraries(wpe-tools PRIVATE wpe_widgets)
add_dependencies(wpe-tools wpe_media)
wpe_deploy_runtime(wpe-tools)
add_library(wpe_widgets STATIC src/gui/canvas.cpp src/gui/pickmenu.cpp src/gui/livesurface.cpp src/gui/window.cpp src/gui/theme.cpp src/gui/effectpanel.cpp src/gui/programdialog.cpp src/gui/maskdialog.cpp
    src/gui/wallpaperdialog.cpp src/gui/videopane.cpp src/gui/webpane.cpp src/gui/rigcanvas.cpp src/gui/rigdialog.cpp src/gui/rigbuilder.cpp src/gui/recoverydialog.cpp src/gui/timelineview.cpp src/gui/timelinedialog.cpp src/gui/particledialog.cpp src/gui/audiodialog.cpp
    src/gui/inspector.cpp src/gui/propertydialog.cpp src/gui/propertydesign.cpp src/gui/scripttext.cpp src/gui/scriptdialog.cpp src/gui/watchdialog.cpp
    src/gui/layerdialog.cpp src/gui/projectiondialog.cpp src/gui/assetdialog.cpp src/gui/fontdialog.cpp src/gui/camerapathdialog.cpp src/gui/exportdialog.cpp src/gui/createdialog.cpp)
target_link_libraries(wpe_widgets PUBLIC wpe_preview Qt6::Widgets)
if(WIN32)
    target_link_libraries(wpe_widgets PRIVATE user32 gdi32)
endif()
add_executable(WPE WIN32 src/gui/main.cpp)
target_link_libraries(WPE PRIVATE wpe_widgets)
add_dependencies(WPE wpe_media)
wpe_deploy_runtime(WPE)
install(TARGETS WPE wpe-pkg wpe-tools RUNTIME DESTINATION .)
install(FILES LICENSE docs/pkg-cli.md docs/tools.md docs/preview.md docs/canvas.md docs/export.md docs/native-preview.md
    docs/authoring.md docs/phase12.md docs/phase13.md docs/phase13-validation.json docs/phase14.md docs/scenescript.md docs/timeline.md docs/particles.md docs/audio.md docs/blending.md docs/fonts.md docs/camera-paths.md docs/effects.md docs/puppet.md docs/recovery.md docs/standalone.md docs/assets.md docs/phase4-validation.json docs/phase5-validation.json
    docs/asset-validation.json docs/ffmpeg-notice.md docs/sample-summary.json docs/phase10-validation.json DESTINATION .)
if(WIN32)
    install(FILES tools/verify_portable.ps1 DESTINATION .)
    install(CODE "include(\"$<TARGET_FILE:wpe-pkg>.runtime.cmake\")")
    install(CODE "include(\"$<TARGET_FILE:wpe-tools>.runtime.cmake\")")
    install(CODE "include(\"$<TARGET_FILE:WPE>.runtime.cmake\")")
    # MSYS2 stores notices next to the toolchain, outside the DLL directory.
    if(MINGW AND EXISTS "${qt_prefix}/share/licenses/qt6-base")
        foreach(component IN ITEMS qt6-base libgcc libstdc++ winpthreads
                                   double-conversion libb2 pcre2 zlib zstd
                                   brotli bzip2 freetype gettext-runtime glib2 graphite2
                                   harfbuzz libiconv libpng md4c lz4 libjpeg-turbo)
            install(DIRECTORY "${qt_prefix}/share/licenses/${component}" DESTINATION licenses)
        endforeach()
        install(DIRECTORY "${qt_prefix}/share/icu" DESTINATION licenses
                FILES_MATCHING PATTERN "LICENSE")
    endif()
endif()

include(CTest)
if(BUILD_TESTING)
    find_package(Qt6 REQUIRED COMPONENTS Test)
    add_executable(tst_pkg tests/tst_pkg.cpp)
    set_target_properties(tst_pkg PROPERTIES AUTOMOC ON)
    target_link_libraries(tst_pkg PRIVATE wpe_pkg Qt6::Test)
    wpe_deploy_runtime(tst_pkg)
    add_test(NAME pkg COMMAND tst_pkg)
    add_executable(tst_scene tests/tst_scene.cpp)
    set_target_properties(tst_scene PROPERTIES AUTOMOC ON)
    target_link_libraries(tst_scene PRIVATE wpe_scene Qt6::Test)
    wpe_deploy_runtime(tst_scene)
    add_test(NAME scene COMMAND tst_scene)
    add_executable(tst_recovery tests/tst_recovery.cpp)
    set_target_properties(tst_recovery PROPERTIES AUTOMOC ON)
    target_link_libraries(tst_recovery PRIVATE wpe_scene Qt6::Test)
    wpe_deploy_runtime(tst_recovery)
    add_test(NAME recovery COMMAND tst_recovery)
    add_executable(tst_assets tests/tst_assets.cpp)
    set_target_properties(tst_assets PROPERTIES AUTOMOC ON)
    target_link_libraries(tst_assets PRIVATE wpe_scene Qt6::Test)
    wpe_deploy_runtime(tst_assets)
    add_test(NAME assets COMMAND tst_assets)
    add_executable(tst_effects tests/tst_effects.cpp)
    set_target_properties(tst_effects PROPERTIES AUTOMOC ON)
    target_link_libraries(tst_effects PRIVATE wpe_scene Qt6::Test)
    wpe_deploy_runtime(tst_effects)
    add_test(NAME effects COMMAND tst_effects)
    add_executable(tst_particles tests/tst_particles.cpp)
    set_target_properties(tst_particles PROPERTIES AUTOMOC ON)
    target_link_libraries(tst_particles PRIVATE wpe_scene Qt6::Test)
    wpe_deploy_runtime(tst_particles)
    add_test(NAME particles COMMAND tst_particles)
    add_executable(tst_rig tests/tst_rig.cpp)
    set_target_properties(tst_rig PROPERTIES AUTOMOC ON)
    target_link_libraries(tst_rig PRIVATE wpe_scene Qt6::Test)
    wpe_deploy_runtime(tst_rig)
    add_test(NAME rig COMMAND tst_rig)
    add_executable(tst_timeline tests/tst_timeline.cpp)
    set_target_properties(tst_timeline PROPERTIES AUTOMOC ON)
    target_link_libraries(tst_timeline PRIVATE wpe_scene Qt6::Test)
    wpe_deploy_runtime(tst_timeline)
    add_test(NAME timeline COMMAND tst_timeline)
    add_executable(tst_livepick tests/tst_livepick.cpp)
    set_target_properties(tst_livepick PROPERTIES AUTOMOC ON)
    target_link_libraries(tst_livepick PRIVATE wpe_preview Qt6::Test)
    wpe_deploy_runtime(tst_livepick)
    add_test(NAME livepick COMMAND tst_livepick)
    add_executable(tst_watch tests/tst_watch.cpp)
    set_target_properties(tst_watch PROPERTIES AUTOMOC ON)
    target_link_libraries(tst_watch PRIVATE wpe_preview Qt6::Test)
    wpe_deploy_runtime(tst_watch)
    add_test(NAME watch COMMAND tst_watch)
    add_executable(tst_texture tests/tst_texture.cpp)
    set_target_properties(tst_texture PROPERTIES AUTOMOC ON)
    target_link_libraries(tst_texture PRIVATE wpe_texture Qt6::Test)
    add_dependencies(tst_texture wpe_media)
    wpe_deploy_runtime(tst_texture)
    add_test(NAME texture COMMAND tst_texture)
    add_executable(tst_standalone tests/tst_standalone.cpp)
    set_target_properties(tst_standalone PROPERTIES AUTOMOC ON)
    target_link_libraries(tst_standalone PRIVATE wpe_preview Qt6::Test)
    add_dependencies(tst_standalone wpe_media)
    wpe_deploy_runtime(tst_standalone)
    add_test(NAME standalone COMMAND tst_standalone)
    add_executable(tst_viewer tests/tst_viewer.cpp)
    set_target_properties(tst_viewer PROPERTIES AUTOMOC ON)
    target_link_libraries(tst_viewer PRIVATE wpe_widgets Qt6::Test)
    add_dependencies(tst_viewer wpe_media)
    wpe_deploy_runtime(tst_viewer)
    add_test(NAME viewer COMMAND tst_viewer -platform offscreen)
    find_package(Python3 3.9 QUIET COMPONENTS Interpreter)
    if(Python3_Interpreter_FOUND)
        add_test(NAME tools COMMAND "${Python3_EXECUTABLE}" -B
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/check_tools.py" "$<TARGET_FILE:wpe-tools>")
    endif()
endif()

set(CPACK_GENERATOR ZIP)
set(CPACK_PACKAGE_NAME wpe-tools)
set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
set(CPACK_PACKAGE_FILE_NAME "${CPACK_PACKAGE_NAME}-${PROJECT_VERSION}-${CMAKE_SYSTEM_NAME}-${CMAKE_SYSTEM_PROCESSOR}")
include(CPack)
