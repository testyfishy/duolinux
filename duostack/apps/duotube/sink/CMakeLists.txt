add_executable(duotube-sink
    duotube_sink.cpp
)

set_target_properties(duotube-sink PROPERTIES
    AUTOMOC OFF
    AUTOUIC OFF
    AUTORCC OFF
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)

target_compile_options(duotube-sink PRIVATE
    -O2
    -Wall
    -Wextra
    -Wpedantic
)

target_link_libraries(duotube-sink PRIVATE
    dl
    pthread
)

install(TARGETS duotube-sink RUNTIME DESTINATION bin)
