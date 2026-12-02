add_library(duotube_core STATIC
    src/tube_models.h
    src/tube_config.h
    src/tube_config.cpp
    src/tube_client.h
    src/tube_client.cpp
    src/tube_sink_client.h
    src/tube_sink_client.cpp
    src/tube_video_widget.h
    src/tube_video_widget.cpp
    src/duotube_app.h
    src/duotube_app.cpp
)

target_include_directories(duotube_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_compile_options(duotube_core PRIVATE -O2 -Wall -Wextra -Wpedantic)
target_compile_definitions(duotube_core PUBLIC
    DUOTUBE_VERSION="${PROJECT_VERSION}"
    QT_NO_KEYWORDS
)

target_link_libraries(duotube_core PUBLIC
    duo_shared
    Qt6::Core
    Qt6::Gui
    Qt6::Widgets
    Qt6::Network
    Qt6::OpenGL
    Qt6::OpenGLWidgets
    Qt6::DBus
)

add_executable(duotube
    src/main.cpp
)
target_compile_options(duotube PRIVATE -O2 -Wall -Wextra -Wpedantic)
target_link_libraries(duotube PRIVATE duotube_core)

add_executable(duotube-selftest
    tests/selftest_main.cpp
)
target_compile_options(duotube-selftest PRIVATE -O2 -Wall -Wextra -Wpedantic)
target_link_libraries(duotube-selftest PRIVATE duotube_core)

install(TARGETS duotube RUNTIME DESTINATION bin)
install(PROGRAMS backend/duotube-backend-worker.py DESTINATION lib/duotube)

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/sink/CMakeLists.txt" AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/sink/duotube_sink.cpp")
    add_subdirectory(sink)
endif()
