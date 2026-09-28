cmake_minimum_required(VERSION 3.15)
project(chess_engine CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(MSVC)
    add_compile_options(/W4 /O2)
else()
    add_compile_options(-Wall -Wextra -O3)
    # Static-link the MinGW runtime so binaries run without the toolchain's DLLs on PATH.
    add_link_options(-static -static-libgcc -static-libstdc++)
endif()

add_library(engine_core
    src/types.cpp
    src/board.cpp
    src/perft.cpp
)
target_include_directories(engine_core PUBLIC src)

add_executable(perft_divide src/main.cpp)
target_link_libraries(perft_divide PRIVATE engine_core)

add_executable(perft_test tests/perft_test.cpp)
target_link_libraries(perft_test PRIVATE engine_core)

enable_testing()
add_test(NAME perft_quick COMMAND perft_test)
