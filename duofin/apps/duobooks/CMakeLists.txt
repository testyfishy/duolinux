cmake_minimum_required(VERSION 3.16)

add_library(duobooks_core STATIC
    src/abs_models.h
    src/abs_config.h
    src/abs_config.cpp
    src/abs_client.h
    src/abs_client.cpp
    src/duobooks_app.h
    src/duobooks_app.cpp
)

target_include_directories(duobooks_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_compile_definitions(duobooks_core PUBLIC DUOBOOKS_VERSION="0.1.0")
target_compile_options(duobooks_core PRIVATE -O2 -Wall -Wextra -Wpedantic)
target_link_libraries(duobooks_core PUBLIC
    duo_shared
    Qt6::Network
)

add_executable(duobooks
    src/main.cpp
)
target_compile_options(duobooks PRIVATE -O2 -Wall -Wextra -Wpedantic)
target_link_libraries(duobooks PRIVATE duobooks_core)

add_executable(duobooks-selftest
    tests/selftest_main.cpp
)
target_compile_options(duobooks-selftest PRIVATE -O2 -Wall -Wextra -Wpedantic)
target_link_libraries(duobooks-selftest PRIVATE duobooks_core)

install(TARGETS duobooks RUNTIME DESTINATION bin)
