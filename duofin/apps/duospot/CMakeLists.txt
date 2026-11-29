add_library(duospot_core STATIC
    src/spot_models.h
    src/spot_config.h
    src/spot_config.cpp
    src/spot_client.h
    src/spot_client.cpp
    src/duospot_app.h
    src/duospot_app.cpp
)

target_include_directories(duospot_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_compile_options(duospot_core PRIVATE -O2 -Wall -Wextra -Wpedantic)
target_compile_definitions(duospot_core PUBLIC
    DUOSPOT_VERSION="${PROJECT_VERSION}"
    QT_NO_KEYWORDS
)

target_link_libraries(duospot_core PUBLIC
    duo_shared
    Qt6::Core
    Qt6::Gui
    Qt6::Widgets
    Qt6::Network
    Qt6::DBus
)

add_executable(duospot
    src/main.cpp
)
target_compile_options(duospot PRIVATE -O2 -Wall -Wextra -Wpedantic)
target_link_libraries(duospot PRIVATE duospot_core)

add_executable(duospot-selftest
    tests/selftest_main.cpp
)
target_compile_options(duospot-selftest PRIVATE -O2 -Wall -Wextra -Wpedantic)
target_link_libraries(duospot-selftest PRIVATE duospot_core)

install(TARGETS duospot RUNTIME DESTINATION bin)
