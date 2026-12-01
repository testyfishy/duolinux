find_package(ZLIB REQUIRED)

add_library(duoread_core STATIC
    src/calibre_models.h
    src/calibre_config.h
    src/calibre_config.cpp
    src/calibre_client.h
    src/calibre_client.cpp
    src/epub_reader.h
    src/epub_reader.cpp
    src/epub_exporter.h
    src/epub_exporter.cpp
    src/entity_memory.h
    src/entity_memory.cpp
    src/lnreader_shims.h
    src/lnreader_shims.cpp
    src/lnreader_engine.h
    src/lnreader_engine.cpp
    src/smooth_reader_canvas.h
    src/smooth_reader_canvas.cpp
    src/duoread_app.h
    src/duoread_app.cpp
)

target_include_directories(duoread_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_compile_options(duoread_core PRIVATE -O2 -Wall -Wextra -Wpedantic)
target_compile_definitions(duoread_core PUBLIC
    DUOREAD_VERSION="${PROJECT_VERSION}"
    QT_NO_KEYWORDS
)

target_link_libraries(duoread_core PUBLIC
    duo_shared
    quickjs_ng
    Qt6::Core
    Qt6::Gui
    Qt6::Widgets
    Qt6::OpenGL
    Qt6::OpenGLWidgets
    Qt6::Network
    Qt6::DBus
    ZLIB::ZLIB
)

add_executable(duoread
    src/main.cpp
)
target_compile_options(duoread PRIVATE -O2 -Wall -Wextra -Wpedantic)
target_link_libraries(duoread PRIVATE duoread_core)

add_executable(duoread-selftest
    tests/selftest_main.cpp
)
target_compile_options(duoread-selftest PRIVATE -O2 -Wall -Wextra -Wpedantic)
target_link_libraries(duoread-selftest PRIVATE duoread_core)

install(TARGETS duoread RUNTIME DESTINATION bin)
