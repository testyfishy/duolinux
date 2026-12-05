cmake_minimum_required(VERSION 3.16)
project(duofin VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)

find_package(Qt6 REQUIRED COMPONENTS
    Core
    Gui
    Widgets
    Network
    OpenGL
    OpenGLWidgets
    DBus
)

find_package(PkgConfig REQUIRED)
pkg_check_modules(MPV REQUIRED IMPORTED_TARGET mpv)

# Strip unused DT_NEEDED shared libraries so apps launch without redundant dynamic-linker overhead.
add_link_options(-Wl,--as-needed)

# Unified SM6125 (Cortex-A73 + Cortex-A53, ARMv8.0-A) optimization flags inherited by all
# DuoStack libraries, apps, QuickJS, and selftests (zero per-target -O2 downgrades).
option(DUO_ENABLE_LTO "Enable GCC/Clang Link-Time Optimization (-flto=auto) for non-Debug builds" ON)
set(DUO_ARCH_OPT_FLAGS "")
if(NOT CMAKE_BUILD_TYPE STREQUAL "Debug")
    list(APPEND DUO_ARCH_OPT_FLAGS -O3)
endif()
if(CMAKE_SYSTEM_PROCESSOR MATCHES "aarch64|arm64|ARM64")
    list(APPEND DUO_ARCH_OPT_FLAGS -march=armv8-a+crc+crypto -mtune=cortex-a73.cortex-a53)
endif()
if(DUO_ENABLE_LTO AND NOT CMAKE_BUILD_TYPE STREQUAL "Debug")
    list(APPEND DUO_ARCH_OPT_FLAGS -flto=auto)
    add_link_options(-flto=auto)
endif()
if(DUO_ARCH_OPT_FLAGS)
    add_compile_options(${DUO_ARCH_OPT_FLAGS})
endif()

add_subdirectory(shared)
add_subdirectory(third_party/quickjs)

add_library(duofin_core STATIC
    src/models.h
    src/config.h
    src/config.cpp
    src/screen_router.h
    src/screen_router.cpp
    src/theme.h
    src/theme.cpp
    src/jellyfin_client.h
    src/jellyfin_client.cpp
    src/mpv_widget.h
    src/mpv_widget.cpp
    src/stage_window.h
    src/stage_window.cpp
    src/deck_window.h
    src/deck_window.cpp
)

target_include_directories(duofin_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_compile_options(duofin_core PRIVATE -Wall -Wextra -Wpedantic)
target_compile_definitions(duofin_core PUBLIC
    DUOFIN_VERSION="${PROJECT_VERSION}"
    QT_NO_KEYWORDS
)

target_link_libraries(duofin_core PUBLIC
    duo_shared
    Qt6::Core
    Qt6::Gui
    Qt6::Widgets
    Qt6::Network
    Qt6::OpenGL
    Qt6::OpenGLWidgets
    Qt6::DBus
)

add_executable(duofin
    src/main.cpp
)
target_compile_options(duofin PRIVATE -Wall -Wextra -Wpedantic)
target_link_libraries(duofin PRIVATE duofin_core)

add_executable(duofin-selftest
    tests/selftest_main.cpp
)
target_compile_options(duofin-selftest PRIVATE -Wall -Wextra -Wpedantic)
target_link_libraries(duofin-selftest PRIVATE duofin_core)

add_subdirectory(apps/duobooks)
add_subdirectory(apps/duomanga)
add_subdirectory(apps/duoread)
add_subdirectory(apps/duotube)
add_subdirectory(apps/duospot)
add_subdirectory(apps/duosetup)
add_subdirectory(apps/duoretroid)
add_subdirectory(apps/duosteam)

install(TARGETS duofin RUNTIME DESTINATION bin)
