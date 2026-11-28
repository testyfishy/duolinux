cmake_minimum_required(VERSION 3.16)
project(duo-daemons LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(PkgConfig REQUIRED)
pkg_check_modules(SYSTEMD REQUIRED IMPORTED_TARGET libsystemd)

add_executable(duo-bottom-backlight duo-bottom-backlight.cpp)
target_compile_options(duo-bottom-backlight PRIVATE -O2 -Wall -Wextra)

add_executable(duo-sys-set duo-sys-set.cpp)
target_compile_options(duo-sys-set PRIVATE -O2 -Wall -Wextra)

add_executable(duo-brightness-guard duo-brightness-guard.cpp)
target_compile_options(duo-brightness-guard PRIVATE -O2 -Wall -Wextra)

add_executable(duo-lid duo-lid.cpp)
target_compile_options(duo-lid PRIVATE -O2 -Wall -Wextra)

add_executable(duo-fan duo-fan.cpp)
target_compile_options(duo-fan PRIVATE -O2 -Wall -Wextra)

add_executable(duo-backkey duo-backkey.cpp)
target_compile_options(duo-backkey PRIVATE -O2 -Wall -Wextra)
target_link_libraries(duo-backkey PRIVATE PkgConfig::SYSTEMD pthread)
