cmake_minimum_required(VERSION 3.16)
project(duolite-control LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

find_package(Qt6 REQUIRED COMPONENTS Core Widgets DBus Network)

add_executable(duo-controller main.cpp)
target_compile_options(duo-controller PRIVATE -O2 -Wall -Wextra)
target_link_options(duo-controller PRIVATE -Wl,--as-needed)
target_link_libraries(duo-controller PRIVATE Qt6::Widgets Qt6::DBus)

add_executable(duo-backup duo_backup.cpp)
target_compile_options(duo-backup PRIVATE -O2 -Wall -Wextra)
target_link_options(duo-backup PRIVATE -Wl,--as-needed)
target_link_libraries(duo-backup PRIVATE Qt6::Core Qt6::Network)
