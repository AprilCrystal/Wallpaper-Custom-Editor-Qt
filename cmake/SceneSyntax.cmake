# SPDX-License-Identifier: LicenseRef-MITNC-1.0
# Parse source as data. We only compile the C parser and generated grammar.
# Do not run the grammar generator, build upstream apps or execute user code.
if(POLICY CMP0135)
    cmake_policy(SET CMP0135 NEW)
endif()
include(FetchContent)
function(wpe_syntax_source name repo commit hash)
    set(archive "${CMAKE_CURRENT_SOURCE_DIR}/build/deps/${name}.tar.gz")
    if(NOT EXISTS "${archive}")
        set(archive "https://codeload.github.com/tree-sitter/${repo}/tar.gz/${commit}")
    endif()
    FetchContent_Declare(${repo}
        URL "${archive}" URL_HASH "SHA256=${hash}"
        SOURCE_SUBDIR "wpe-source-only")
    FetchContent_MakeAvailable(${repo})
    set(${repo}_SOURCE_DIR "${${repo}_SOURCE_DIR}" PARENT_SCOPE)
endfunction()

wpe_syntax_source(tree-sitter-0.25.10 tree-sitter
    da6fe9beb4f7f67beb75914ca8e0d48ae48d6406
    d7ccf512347cac69a151ff174140ae6563ea01c6424b62dd963c977cfa8a0992)
wpe_syntax_source(tree-sitter-javascript-0.25.0 tree-sitter-javascript
    44c892e0be055ac465d5eeddae6d3e194424e7de
    a13fa28148e41bb939b2c2b8cd73c4b4295273b70cbac55a7a589020f52b9611)

wpe_syntax_source(tree-sitter-html-0.23.2 tree-sitter-html
    5a5ca8551a179998360b4a4ca2c0f366a35acc03
    5a198c1bb13ad848ccf2b91dca3d8ac39af63f4da98ad4814b8e27107889eb94)
wpe_syntax_source(tree-sitter-css-0.23.2 tree-sitter-css
    c0d581e32d183a536731ed6c3a72758b27e20411
    1c0806226b445b89e2a880408a007178622bcdae846e340d566bcd97ea4ff7ca)

set(ts "${tree-sitter_SOURCE_DIR}/lib")
set(js "${tree-sitter-javascript_SOURCE_DIR}/src")
set(html "${tree-sitter-html_SOURCE_DIR}/src")
set(css "${tree-sitter-css_SOURCE_DIR}/src")
add_library(wpe_syntax STATIC "${ts}/src/lib.c" "${js}/parser.c" "${js}/scanner.c"
    "${html}/parser.c" "${html}/scanner.c" "${css}/parser.c" "${css}/scanner.c")
target_include_directories(wpe_syntax PUBLIC "${ts}/include" PRIVATE "${ts}/src" "${js}")
set_target_properties(wpe_syntax PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON)
install(FILES "${tree-sitter_SOURCE_DIR}/LICENSE" DESTINATION licenses/tree-sitter)
install(FILES "${ts}/src/unicode/LICENSE" DESTINATION licenses/tree-sitter/unicode)
install(FILES "${tree-sitter-javascript_SOURCE_DIR}/LICENSE" DESTINATION licenses/tree-sitter-javascript)
install(FILES "${tree-sitter-html_SOURCE_DIR}/LICENSE" DESTINATION licenses/tree-sitter-html)
install(FILES "${tree-sitter-css_SOURCE_DIR}/LICENSE" DESTINATION licenses/tree-sitter-css)
