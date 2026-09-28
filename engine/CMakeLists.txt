cmake_minimum_required(VERSION 3.15)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(MINGW)
    # Static-link the MinGW runtime so binaries run without the toolchain's DLLs on PATH.
    # (Linux doesn't need this, and it's incompatible with -fsanitize=address anyway.)
    add_link_options(-static -static-libgcc -static-libstdc++)
endif()

add_library(engine_core
    src/types.cpp
    src/board.cpp
    src/perft.cpp
    src/zobrist.cpp
)
target_include_directories(engine_core PUBLIC src)

add_executable(perft_divide src/main.cpp)
target_link_libraries(perft_divide PRIVATE engine_core)

add_executable(perft_test tests/perft_test.cpp)
target_link_libraries(perft_test PRIVATE engine_core)

add_test(NAME perft_quick COMMAND perft_test)

# The Phase 1 acceptance depths (depth 6 start position, depth 5 on the
# tricky positions) take ~1 minute total -- fine to run locally before a
# commit, too slow for every push. Labeled "slow" so CI can exclude it
# (ctest -LE slow) while still running it explicitly on demand (ctest -L slow).
add_test(NAME perft_full COMMAND perft_test --full)
set_tests_properties(perft_full PROPERTIES LABELS "slow" TIMEOUT 300)

include(FetchContent)
FetchContent_Declare(
    googletest
    GIT_REPOSITORY https://github.com/google/googletest.git
    GIT_TAG v1.15.2
)
# Match the parent project's runtime/exception settings on MSVC.
set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(googletest)

add_executable(unit_tests
    tests/sanity_test.cpp
    tests/special_rules_test.cpp
    tests/fen_test.cpp
    tests/castling_test.cpp
)
target_link_libraries(unit_tests PRIVATE engine_core GTest::gtest_main)

include(GoogleTest)
gtest_discover_tests(unit_tests)
