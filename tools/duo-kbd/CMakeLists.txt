cmake_minimum_required(VERSION 3.16)
project(duo-kbd LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_C_STANDARD 11)

find_package(PkgConfig REQUIRED)
find_package(Threads REQUIRED)
pkg_check_modules(WAYLAND_CLIENT REQUIRED IMPORTED_TARGET wayland-client)
pkg_check_modules(CAIRO REQUIRED IMPORTED_TARGET cairo)
pkg_check_modules(PANGOCAIRO REQUIRED IMPORTED_TARGET pangocairo)
pkg_check_modules(PANGO REQUIRED IMPORTED_TARGET pango)
pkg_check_modules(XKBCOMMON REQUIRED IMPORTED_TARGET xkbcommon)

find_program(WAYLAND_SCANNER wayland-scanner REQUIRED)

set(PROTO_OUT_DIR "${CMAKE_CURRENT_BINARY_DIR}/proto")
file(MAKE_DIRECTORY "${PROTO_OUT_DIR}")

set(PROTO_XMLS
    wlr-layer-shell-unstable-v1
    virtual-keyboard-unstable-v1
    xdg-shell
    fractional-scale-v1
    viewporter
)

set(PROTO_SRCS "")
set(PROTO_HDRS "")

foreach(P IN LISTS PROTO_XMLS)
    set(XML_FILE "${CMAKE_CURRENT_SOURCE_DIR}/proto/${P}.xml")
    set(HDR_FILE "${PROTO_OUT_DIR}/${P}-client-protocol.h")
    set(SRC_FILE "${PROTO_OUT_DIR}/${P}-protocol.c")
    add_custom_command(
        OUTPUT "${HDR_FILE}"
        COMMAND "${WAYLAND_SCANNER}" client-header "${XML_FILE}" "${HDR_FILE}"
        DEPENDS "${XML_FILE}"
        COMMENT "Generating ${P}-client-protocol.h"
    )
    add_custom_command(
        OUTPUT "${SRC_FILE}"
        COMMAND "${WAYLAND_SCANNER}" private-code "${XML_FILE}" "${SRC_FILE}"
        DEPENDS "${XML_FILE}"
        COMMENT "Generating ${P}-protocol.c"
    )
    list(APPEND PROTO_HDRS "${HDR_FILE}")
    list(APPEND PROTO_SRCS "${SRC_FILE}")
endforeach()

add_library(duo-kbd-proto STATIC ${PROTO_SRCS} ${PROTO_HDRS})
target_include_directories(duo-kbd-proto PUBLIC "${PROTO_OUT_DIR}")
target_link_libraries(duo-kbd-proto PUBLIC PkgConfig::WAYLAND_CLIENT)

add_library(duo-kbd-core STATIC
    src/layout.cpp
    src/engine.cpp
    src/renderer.cpp
    src/voice.cpp
    src/clipboard.cpp
)
target_include_directories(duo-kbd-core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_compile_options(duo-kbd-core PRIVATE -O2 -Wall -Wextra -Werror=return-type)
target_link_libraries(duo-kbd-core PUBLIC
    PkgConfig::CAIRO
    PkgConfig::PANGOCAIRO
    PkgConfig::PANGO
    Threads::Threads
    ${CMAKE_DL_LIBS}
    m
)

add_executable(duo-kbd
    src/input_emitter.cpp
    src/haptics.cpp
    src/main.cpp
)
target_compile_options(duo-kbd PRIVATE -O2 -Wall -Wextra -Werror=return-type)
target_link_libraries(duo-kbd PRIVATE
    duo-kbd-core
    duo-kbd-proto
    PkgConfig::WAYLAND_CLIENT
    PkgConfig::XKBCOMMON
)

enable_testing()
add_executable(duo-kbd-tests
    tests/test_engine.cpp
)
target_compile_options(duo-kbd-tests PRIVATE -O2 -Wall -Wextra -Werror=return-type)
target_link_libraries(duo-kbd-tests PRIVATE duo-kbd-core)
add_test(NAME duo_kbd_tests COMMAND duo-kbd-tests)
