add_library(duosteam_core STATIC
    src/steam_feasibility.h
    src/steam_feasibility.cpp
    src/steam_models.h
    src/pe_inspector.h
    src/pe_inspector.cpp
    src/save_snapshotter.h
    src/save_snapshotter.cpp
    src/steam_library.h
    src/steam_library.cpp
    src/steam_pb_wire.h
    src/steam_cm_socket.h
    src/steam_cm_socket.cpp
    src/steam_cloud_paths.h
    src/steam_cloud_paths.cpp
    src/steam_cloud_manager.h
    src/steam_cloud_manager.cpp
    src/steam_auth_depot.h
    src/steam_auth_depot.cpp
    src/pc_input_bridge.h
    src/pc_input_bridge.cpp
    src/duosteam_app.h
    src/duosteam_app.cpp
)

target_include_directories(duosteam_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
if(CMAKE_SYSTEM_PROCESSOR MATCHES "aarch64|arm64|ARM64")
    target_compile_options(duosteam_core PRIVATE -O2 -march=armv8-a+crc+crypto -mtune=cortex-a73.cortex-a53 -Wall -Wextra -Wpedantic)
else()
    target_compile_options(duosteam_core PRIVATE -O2 -Wall -Wextra -Wpedantic)
endif()
target_compile_definitions(duosteam_core PUBLIC
    DUOSTEAM_VERSION="${PROJECT_VERSION}"
    QT_NO_KEYWORDS
)

target_link_libraries(duosteam_core PUBLIC
    duo_shared
    Qt6::Core
    Qt6::Gui
    Qt6::Widgets
    Qt6::Network
    Qt6::OpenGL
    Qt6::OpenGLWidgets
    Qt6::DBus
    ${CMAKE_DL_LIBS}
)

add_executable(duosteam
    src/main.cpp
)
if(CMAKE_SYSTEM_PROCESSOR MATCHES "aarch64|arm64|ARM64")
    target_compile_options(duosteam PRIVATE -O2 -march=armv8-a+crc+crypto -mtune=cortex-a73.cortex-a53 -Wall -Wextra -Wpedantic)
else()
    target_compile_options(duosteam PRIVATE -O2 -Wall -Wextra -Wpedantic)
endif()
target_link_libraries(duosteam PRIVATE duosteam_core)

add_executable(duosteam-selftest
    tests/selftest_main.cpp
)
if(CMAKE_SYSTEM_PROCESSOR MATCHES "aarch64|arm64|ARM64")
    target_compile_options(duosteam-selftest PRIVATE -O2 -march=armv8-a+crc+crypto -mtune=cortex-a73.cortex-a53 -Wall -Wextra -Wpedantic)
else()
    target_compile_options(duosteam-selftest PRIVATE -O2 -Wall -Wextra -Wpedantic)
endif()
target_link_libraries(duosteam-selftest PRIVATE duosteam_core)

install(TARGETS duosteam RUNTIME DESTINATION bin)
