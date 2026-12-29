cmake_minimum_required(VERSION 3.21)
project(WallpaperCustomEditor VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(MSVC)
    add_compile_options(/utf-8)
endif()

find_package(Qt6 6.5 REQUIRED COMPONENTS Core)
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

add_executable(wpe-pkg src/cli/main.cpp)
target_link_libraries(wpe-pkg PRIVATE wpe_pkg)
wpe_deploy_runtime(wpe-pkg)
install(TARGETS wpe-pkg RUNTIME DESTINATION .)
install(FILES LICENSE DESTINATION .)
if(WIN32)
    install(CODE "include(\"$<TARGET_FILE:wpe-pkg>.runtime.cmake\")")
endif()

include(CTest)
if(BUILD_TESTING)
    find_package(Qt6 REQUIRED COMPONENTS Test)
    add_executable(tst_pkg tests/tst_pkg.cpp)
    set_target_properties(tst_pkg PROPERTIES AUTOMOC ON)
    target_link_libraries(tst_pkg PRIVATE wpe_pkg Qt6::Test)
    wpe_deploy_runtime(tst_pkg)
    add_test(NAME pkg COMMAND tst_pkg)
endif()
