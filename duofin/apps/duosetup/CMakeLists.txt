add_library(duosetup_core STATIC
    src/setup_store.h
    src/setup_store.cpp
    src/account_manager.h
    src/account_manager.cpp
    src/duosetup_app.h
    src/duosetup_app.cpp
)

target_include_directories(duosetup_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_compile_options(duosetup_core PRIVATE -O2 -Wall -Wextra -Wpedantic)
target_compile_definitions(duosetup_core PUBLIC
    DUOSETUP_VERSION="${PROJECT_VERSION}"
    QT_NO_KEYWORDS
)

target_link_libraries(duosetup_core PUBLIC
    duo_shared
    Qt6::Core
    Qt6::Gui
    Qt6::Widgets
    Qt6::Network
    Qt6::DBus
)

add_executable(duosetup
    src/main.cpp
)
target_compile_options(duosetup PRIVATE -O2 -Wall -Wextra -Wpedantic)
target_link_libraries(duosetup PRIVATE duosetup_core)

add_executable(duosetup-selftest
    tests/selftest_main.cpp
)
target_compile_options(duosetup-selftest PRIVATE -O2 -Wall -Wextra -Wpedantic)
target_link_libraries(duosetup-selftest PRIVATE duosetup_core)

install(TARGETS duosetup RUNTIME DESTINATION bin)
