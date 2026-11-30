cmake_minimum_required(VERSION 3.16)

add_library(duo_shared STATIC
    duo_theme.h
    duo_theme.cpp
    duo_screen_router.h
    duo_screen_router.cpp
    duo_mpv_dl.h
    duo_mpv_dl.cpp
    duo_mpv_audio.h
    duo_mpv_audio.cpp
    duo_gamepad.h
    duo_gamepad.cpp
    duo_icon.h
    duo_icon.cpp
    duo_ui.h
    duo_ui.cpp
    duo_osk.h
    duo_osk.cpp
    duo_power.h
    duo_power.cpp
    duo_stage_gestures.h
    duo_stage_gestures.cpp
    duo_haptics.h
    duo_haptics.cpp
    duo_paths.h
    duo_paths.cpp
)

target_include_directories(duo_shared PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}"
    ${MPV_INCLUDE_DIRS}
)
target_compile_options(duo_shared PRIVATE -O2 -Wall -Wextra -Wpedantic)
target_compile_definitions(duo_shared PUBLIC QT_NO_KEYWORDS)

target_link_libraries(duo_shared PUBLIC
    Qt6::Core
    Qt6::Gui
    Qt6::Widgets
    Qt6::DBus
    ${CMAKE_DL_LIBS}
)
