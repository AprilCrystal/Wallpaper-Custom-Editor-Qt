cmake_minimum_required(VERSION 3.21)
project(WallpaperCustomEditor VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(MSVC)
    add_compile_options(/utf-8)
endif()

find_package(Qt6 6.5 REQUIRED COMPONENTS Core Gui)
function(wpe_deploy_runtime target)
    if(WIN32)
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

add_library(wpe_scene STATIC src/scene/document.cpp src/scene/jsonedit.cpp src/scene/resources.cpp)
target_link_libraries(wpe_scene PUBLIC wpe_pkg Qt6::Gui)

add_executable(wpe-pkg src/cli/main.cpp)
target_link_libraries(wpe-pkg PRIVATE wpe_pkg)
wpe_deploy_runtime(wpe-pkg)
install(TARGETS wpe-pkg RUNTIME DESTINATION .)
install(FILES LICENSE docs/pkg-cli.md DESTINATION .)
if(WIN32)
    install(CODE "include(\"$<TARGET_FILE:wpe-pkg>.runtime.cmake\")")
    # MSYS2 stores notices next to the toolchain, outside the DLL directory.
    get_filename_component(qt_prefix "${Qt6Core_DIR}/../../.." ABSOLUTE)
    if(MINGW AND EXISTS "${qt_prefix}/share/licenses/qt6-base")
        foreach(component IN ITEMS qt6-base libgcc libstdc++ winpthreads
                                   double-conversion libb2 pcre2 zlib zstd)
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
endif()

set(CPACK_GENERATOR ZIP)
set(CPACK_PACKAGE_NAME wpe-pkg)
set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
set(CPACK_PACKAGE_FILE_NAME "wpe-pkg-${PROJECT_VERSION}-${CMAKE_SYSTEM_NAME}-${CMAKE_SYSTEM_PROCESSOR}")
include(CPack)
