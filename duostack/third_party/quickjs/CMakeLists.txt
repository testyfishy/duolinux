add_library(quickjs_ng STATIC
    dtoa.c
    libregexp.c
    libunicode.c
    quickjs.c
)

set_target_properties(quickjs_ng PROPERTIES
    C_STANDARD 11
    C_STANDARD_REQUIRED ON
    C_EXTENSIONS ON
)

target_include_directories(quickjs_ng PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_definitions(quickjs_ng PRIVATE
    _GNU_SOURCE
    CONFIG_VERSION="0.18.0-ng"
)
target_compile_options(quickjs_ng PRIVATE -O2 -Wno-unused-parameter -Wno-sign-compare -Wno-missing-field-initializers -Wno-implicit-fallthrough)
target_link_libraries(quickjs_ng PUBLIC m pthread)
