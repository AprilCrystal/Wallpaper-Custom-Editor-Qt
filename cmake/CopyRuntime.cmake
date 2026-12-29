# Run after linking. MinGW's QtCore also depends on ICU, PCRE2 and other
# libraries not represented by CMake's imported Qt targets.
cmake_minimum_required(VERSION 3.21)
if(POLICY CMP0207)
    cmake_policy(SET CMP0207 NEW)
endif()
if(objdump AND EXISTS "${objdump}")
    set(CMAKE_GET_RUNTIME_DEPENDENCIES_TOOL objdump)
    set(CMAKE_GET_RUNTIME_DEPENDENCIES_COMMAND "${objdump}")
endif()
get_filename_component(destination "${executable}" DIRECTORY)
file(LOCK "${destination}/.runtime.lock" GUARD PROCESS TIMEOUT 120)
file(GET_RUNTIME_DEPENDENCIES
    EXECUTABLES "${executable}"
    DIRECTORIES "${qt_bin}" "${compiler_bin}"
    PRE_EXCLUDE_REGEXES "^api-ms-" "^ext-ms-"
    POST_EXCLUDE_REGEXES "[/\\\\][Ss]ystem32[/\\\\]"
    RESOLVED_DEPENDENCIES_VAR dependencies
    CONFLICTING_DEPENDENCIES_PREFIX conflicts)
# Test and CLI share a build directory. The first executable may already
# have deployed a second copy of a toolchain dependency.
list(APPEND dependencies ${conflicts_FILENAMES})
set(runtime "")
foreach(dep IN LISTS dependencies)
    get_filename_component(name "${dep}" NAME)
    # Always refresh from the toolchain, even if discovery found a local DLL.
    foreach(root IN ITEMS "${qt_bin}" "${compiler_bin}")
        if(EXISTS "${root}/${name}")
            file(COPY_FILE "${root}/${name}" "${destination}/${name}" ONLY_IF_DIFFERENT)
            list(APPEND runtime "${destination}/${name}")
            break()
        endif()
    endforeach()
endforeach()
# Keep the install set specific to the CLI. QtTest belongs to the test runner.
string(JOIN "\" \"" paths ${runtime})
file(WRITE "${executable}.runtime.cmake"
    "file(INSTALL DESTINATION \"\${CMAKE_INSTALL_PREFIX}\" TYPE FILE FILES \"${paths}\")\n")
