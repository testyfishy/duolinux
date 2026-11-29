cmake_minimum_required(VERSION 3.16)
project(duofin VERSION 0.1.0 LANGUAGES CXX)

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

add_executable(duofin
    src/main.cpp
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

target_compile_options(duofin PRIVATE -O2 -Wall -Wextra -Wpedantic)
target_compile_definitions(duofin PRIVATE
    DUOFIN_VERSION="${PROJECT_VERSION}"
    QT_NO_KEYWORDS
)

target_link_libraries(duofin PRIVATE
    Qt6::Core
    Qt6::Gui
    Qt6::Widgets
    Qt6::Network
    Qt6::OpenGL
    Qt6::OpenGLWidgets
    Qt6::DBus
    PkgConfig::MPV
)

install(TARGETS duofin RUNTIME DESTINATION bin)
