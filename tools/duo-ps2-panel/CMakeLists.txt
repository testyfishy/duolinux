cmake_minimum_required(VERSION 3.16)
project(duo-ps2-panel LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

find_package(Qt6 REQUIRED COMPONENTS Widgets Gui Core)

add_executable(duo-ps2-panel
    main.cpp
    duo_ps2_panel_shm.h
)

target_link_libraries(duo-ps2-panel PRIVATE Qt6::Widgets Qt6::Gui Qt6::Core rt pthread)
target_compile_options(duo-ps2-panel PRIVATE -O3 -Wall -Wextra -Wno-unused-parameter)
