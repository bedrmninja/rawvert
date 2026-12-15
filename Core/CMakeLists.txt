# Desktop build of the core, for tests and the rv_cli tool.
# Run scripts/build-libraw.sh host first.
cmake_minimum_required(VERSION 3.16)
project(rawvert_core CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(VENDOR ${CMAKE_CURRENT_SOURCE_DIR}/../Vendor)
find_package(ZLIB REQUIRED)
find_package(Threads REQUIRED)

add_library(rawvert_core STATIC src/rawvert_core.cpp src/look.cpp src/presets.cpp src/denoise.cpp)
target_include_directories(rawvert_core PUBLIC include PRIVATE ${VENDOR}/LibRaw-src)
target_compile_options(rawvert_core PRIVATE -Wall -Wextra)
target_link_libraries(rawvert_core PUBLIC ${VENDOR}/host/libraw_r.a ZLIB::ZLIB Threads::Threads)

add_executable(test_core tests/test_core.cpp)
target_link_libraries(test_core rawvert_core)

add_executable(rv_cli tests/rv_cli.cpp)
target_link_libraries(rv_cli rawvert_core)

enable_testing()
add_test(NAME test_core COMMAND test_core)

add_executable(fit_look ../tools/fit_look.cpp)
target_link_libraries(fit_look rawvert_core)
