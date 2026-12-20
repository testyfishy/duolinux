cmake_minimum_required(VERSION 3.16)

find_package(ZLIB REQUIRED)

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
    duo_system_audio.h
    duo_system_audio.cpp
    duo_haptics.h
    duo_haptics.cpp
    duo_paths.h
    duo_paths.cpp
    duo_dark_trackpad.h
    duo_dark_trackpad.cpp
    duo_sqlite_store.h
    duo_sqlite_store.cpp
    duo_chapter_pack.h
    duo_chapter_pack.cpp
    duo_native_dom.h
    duo_native_dom.cpp
    duo_native_dom_qjs.cpp
)

target_include_directories(duo_shared PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}"
    ${MPV_INCLUDE_DIRS}
)
target_include_directories(duo_shared SYSTEM PRIVATE
    "${CMAKE_SOURCE_DIR}/third_party/quickjs"
)
target_compile_options(duo_shared PRIVATE -Wall -Wextra -Wpedantic)
target_compile_definitions(duo_shared PUBLIC QT_NO_KEYWORDS)

target_link_libraries(duo_shared PUBLIC
    Qt6::Core
    Qt6::Gui
    Qt6::Widgets
    Qt6::DBus
    ZLIB::ZLIB
    ${CMAKE_DL_LIBS}
)
