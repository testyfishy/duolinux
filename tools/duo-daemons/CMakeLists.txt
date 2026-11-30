cmake_minimum_required(VERSION 3.16)
project(duo-daemons LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(PkgConfig REQUIRED)
pkg_check_modules(SYSTEMD REQUIRED IMPORTED_TARGET libsystemd)
pkg_check_modules(YAMLCPP REQUIRED IMPORTED_TARGET yaml-cpp)

add_executable(duo-bottom-backlight duo-bottom-backlight.cpp)
target_compile_options(duo-bottom-backlight PRIVATE -O2 -Wall -Wextra)

add_executable(duo-sys-set duo-sys-set.cpp)
target_compile_options(duo-sys-set PRIVATE -O2 -Wall -Wextra)

add_executable(duo-brightness-guard duo-brightness-guard.cpp)
target_compile_options(duo-brightness-guard PRIVATE -O2 -Wall -Wextra)

add_executable(duo-lid duo-lid.cpp)
target_compile_options(duo-lid PRIVATE -O2 -Wall -Wextra)

add_executable(duo-fan duo-fan.cpp)
target_compile_options(duo-fan PRIVATE -O2 -Wall -Wextra)

add_executable(duo-backkey duo-backkey.cpp)
target_compile_options(duo-backkey PRIVATE -O2 -Wall -Wextra)
target_link_libraries(duo-backkey PRIVATE PkgConfig::SYSTEMD pthread)

add_executable(duo-touch-rclick duo-touch-rclick.cpp)
target_compile_options(duo-touch-rclick PRIVATE -O2 -Wall -Wextra)

add_executable(duo-bottom-bar duo-bottom-bar.cpp)
target_compile_options(duo-bottom-bar PRIVATE -O2 -Wall -Wextra)
target_link_libraries(duo-bottom-bar PRIVATE PkgConfig::SYSTEMD)

add_executable(duo-controller-apply duo-controller-apply.cpp)
target_compile_options(duo-controller-apply PRIVATE -O2 -Wall -Wextra)
target_link_libraries(duo-controller-apply PRIVATE PkgConfig::YAMLCPP)

# Standardized Wayland layer-shell countdown overlay (built when Wayland+Cairo+Pango are available)
pkg_check_modules(WAYLAND_CLIENT IMPORTED_TARGET wayland-client)
pkg_check_modules(CAIRO IMPORTED_TARGET cairo)
pkg_check_modules(PANGOCAIRO IMPORTED_TARGET pangocairo)
find_program(WAYLAND_SCANNER wayland-scanner)

if(WAYLAND_CLIENT_FOUND AND CAIRO_FOUND AND PANGOCAIRO_FOUND AND WAYLAND_SCANNER)
    set(OVERLAY_PROTO_DIR "${CMAKE_CURRENT_BINARY_DIR}/overlay-proto")
    file(MAKE_DIRECTORY "${OVERLAY_PROTO_DIR}")
    set(KBD_PROTO_SRC "${CMAKE_CURRENT_SOURCE_DIR}/../duo-kbd/proto")
    set(OVERLAY_PROTO_SRCS "")
    set(OVERLAY_PROTO_HDRS "")
    foreach(P IN ITEMS wlr-layer-shell-unstable-v1 xdg-shell viewporter)
        set(XML_FILE "${KBD_PROTO_SRC}/${P}.xml")
        set(HDR_FILE "${OVERLAY_PROTO_DIR}/${P}-client-protocol.h")
        set(SRC_FILE "${OVERLAY_PROTO_DIR}/${P}-protocol.c")
        add_custom_command(
            OUTPUT "${HDR_FILE}"
            COMMAND "${WAYLAND_SCANNER}" client-header "${XML_FILE}" "${HDR_FILE}"
            DEPENDS "${XML_FILE}"
        )
        add_custom_command(
            OUTPUT "${SRC_FILE}"
            COMMAND "${WAYLAND_SCANNER}" private-code "${XML_FILE}" "${SRC_FILE}"
            DEPENDS "${XML_FILE}"
        )
        list(APPEND OVERLAY_PROTO_HDRS "${HDR_FILE}")
        list(APPEND OVERLAY_PROTO_SRCS "${SRC_FILE}")
    endforeach()
    enable_language(C)
    add_executable(duo-hold-overlay
        duo-hold-overlay.cpp
        ${OVERLAY_PROTO_SRCS}
        ${OVERLAY_PROTO_HDRS}
    )
    target_include_directories(duo-hold-overlay PRIVATE "${OVERLAY_PROTO_DIR}")
    target_compile_options(duo-hold-overlay PRIVATE -O2 -Wall -Wextra)
    target_link_libraries(duo-hold-overlay PRIVATE
        PkgConfig::WAYLAND_CLIENT
        PkgConfig::CAIRO
        PkgConfig::PANGOCAIRO
        m
    )
endif()
