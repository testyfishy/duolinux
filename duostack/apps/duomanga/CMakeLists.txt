cmake_minimum_required(VERSION 3.16)

add_library(duomanga_core STATIC
    src/kavita_models.h
    src/kavita_config.h
    src/kavita_config.cpp
    src/kavita_client.h
    src/kavita_client.cpp
    src/suwayomi_client.h
    src/suwayomi_client.cpp
    src/mangayomi_shims.h
    src/mangayomi_shims.cpp
    src/mangayomi_engine.h
    src/mangayomi_engine.cpp
    src/smooth_manga_canvas.h
    src/smooth_manga_canvas.cpp
    src/manga_loupe_widget.h
    src/manga_loupe_widget.cpp
    src/duomanga_app.h
    src/duomanga_app.cpp
)

target_include_directories(duomanga_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_compile_definitions(duomanga_core PUBLIC DUOMANGA_VERSION="0.3.0")
if(CMAKE_SYSTEM_PROCESSOR MATCHES "aarch64|arm64|ARM64")
    target_compile_options(duomanga_core PRIVATE -O2 -march=armv8-a+crc+crypto -mtune=cortex-a73.cortex-a53 -Wall -Wextra -Wpedantic)
else()
    target_compile_options(duomanga_core PRIVATE -O2 -Wall -Wextra -Wpedantic)
endif()
target_link_libraries(duomanga_core PUBLIC
    duo_shared
    quickjs_ng
    Qt6::Network
    Qt6::OpenGL
    Qt6::OpenGLWidgets
)

add_executable(duomanga
    src/main.cpp
)
target_compile_options(duomanga PRIVATE -O2 -Wall -Wextra -Wpedantic)
target_link_libraries(duomanga PRIVATE duomanga_core)

add_executable(duomanga-selftest
    tests/selftest_main.cpp
)
target_compile_options(duomanga-selftest PRIVATE -O2 -Wall -Wextra -Wpedantic)
target_link_libraries(duomanga-selftest PRIVATE duomanga_core)

install(TARGETS duomanga RUNTIME DESTINATION bin)
