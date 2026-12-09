find_package(ZLIB REQUIRED)

add_library(duoretroid_core STATIC
    src/libretro.h
    src/romm_models.h
    src/romm_client.h
    src/romm_client.cpp
    src/romm_download_manager.h
    src/romm_download_manager.cpp
    src/romm_sync_manager.h
    src/romm_sync_manager.cpp
    src/retroid_models.h
    src/port_manager.h
    src/port_manager.cpp
    src/retroid_library.h
    src/retroid_library.cpp
    src/retro_gl_canvas.h
    src/retro_gl_canvas.cpp
    src/libretro_host.h
    src/libretro_host.cpp
    src/duoretroid_app.h
    src/duoretroid_app.cpp
)

target_include_directories(duoretroid_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_compile_options(duoretroid_core PRIVATE -Wall -Wextra -Wpedantic)
target_compile_definitions(duoretroid_core PUBLIC
    DUORETROID_VERSION="${PROJECT_VERSION}"
    QT_NO_KEYWORDS
)

target_link_libraries(duoretroid_core PUBLIC
    duo_shared
    Qt6::Core
    Qt6::Gui
    Qt6::Widgets
    Qt6::Network
    Qt6::OpenGL
    Qt6::OpenGLWidgets
    Qt6::DBus
    ZLIB::ZLIB
    ${CMAKE_DL_LIBS}
)

add_executable(duoretroid
    src/main.cpp
)
target_compile_options(duoretroid PRIVATE -Wall -Wextra -Wpedantic)
target_link_libraries(duoretroid PRIVATE duoretroid_core)

# Synthetic ABI-exact ARM64 libretro core for hardware selftest verification
add_library(mock_ds_libretro MODULE
    tests/mock_ds_libretro.c
)
set_target_properties(mock_ds_libretro PROPERTIES PREFIX "")
target_include_directories(mock_ds_libretro PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_compile_options(mock_ds_libretro PRIVATE -Wall -Wextra)

add_executable(duoretroid-selftest
    tests/selftest_main.cpp
)
target_compile_options(duoretroid-selftest PRIVATE -Wall -Wextra -Wpedantic)
target_link_libraries(duoretroid-selftest PRIVATE duoretroid_core)

install(TARGETS duoretroid RUNTIME DESTINATION bin)
