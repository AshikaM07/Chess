cmake_minimum_required(VERSION 3.15)
project(chess CXX)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

# Sanitizers need libasan/libubsan, which this repo's Windows/MinGW toolchain
# doesn't ship (see docs/LOG.md). Default them on everywhere except MinGW;
# override with -DENABLE_SANITIZERS=ON/OFF (e.g. under WSL, where they work).
if(NOT DEFINED ENABLE_SANITIZERS)
    if(MINGW OR ANDROID)
        set(ENABLE_SANITIZERS_DEFAULT OFF)
    else()
        set(ENABLE_SANITIZERS_DEFAULT ON)
    endif()
endif()
option(ENABLE_SANITIZERS "Build Debug with -fsanitize=address,undefined" ${ENABLE_SANITIZERS_DEFAULT})

add_compile_options(-Wall -Wextra -Wpedantic -Werror)
add_compile_options("$<$<CONFIG:Debug>:-g;-O0>")
add_compile_options("$<$<CONFIG:Release>:-O3>")
# Not when cross-compiling for Android: the build machine isn't the phone.
if(NOT MSVC AND NOT EMSCRIPTEN AND NOT ANDROID)
    add_compile_options("$<$<CONFIG:Release>:-march=native>")
endif()

if(ENABLE_SANITIZERS)
    add_compile_options("$<$<CONFIG:Debug>:-fsanitize=address,undefined>")
    add_link_options("$<$<CONFIG:Debug>:-fsanitize=address,undefined>")
endif()

enable_testing()
add_subdirectory(engine)
