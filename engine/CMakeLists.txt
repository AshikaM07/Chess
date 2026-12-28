cmake_minimum_required(VERSION 3.15)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(MINGW)
    # Static-link the MinGW runtime so binaries run without the toolchain's DLLs on PATH.
    # (Linux doesn't need this, and it's incompatible with -fsanitize=address anyway.)
    add_link_options(-static -static-libgcc -static-libstdc++)
endif()

if(EMSCRIPTEN)
    # WebAssembly build (Phase 3, DESIGN.md "The engine in WebAssembly").
    # Every object must be built with -pthread (shared memory), and every
    # binary links with the same fixed heap: 128 MiB, no growth (growth with
    # pthreads slows every memory access). 2 MiB stacks for the main thread
    # and the search thread, as natively (Emscripten's default is 64 KiB,
    # too small for the search's recursion). One pre-started pthread, so the
    # search thread starts without waiting on the browser's event loop.
    # WebAssembly SIMD everywhere: the site checks for it before loading the
    # engine (web/lib/support.ts; DESIGN.md, "The net on the website").
    add_compile_options(-pthread -msimd128)
    add_link_options(-pthread
        -sINITIAL_MEMORY=134217728 -sALLOW_MEMORY_GROWTH=0
        -sSTACK_SIZE=2097152               # main thread (bench runs here)
        -sDEFAULT_PTHREAD_STACK_SIZE=2097152  # the search thread (std::thread)
        -sPTHREAD_POOL_SIZE=1
        "$<$<CONFIG:Release>:-O3>")
endif()

find_package(Threads REQUIRED)

add_library(engine_core
    src/types.cpp
    src/board.cpp
    src/bitboard.cpp
    src/magic.cpp
    src/zobrist.cpp
    src/eval.cpp
    src/search.cpp
    src/tt.cpp
    src/see.cpp
    src/san.cpp
    src/uci.cpp
    src/bench.cpp
    src/packed.cpp
    src/nnue.cpp
)
target_include_directories(engine_core PUBLIC src)
target_link_libraries(engine_core PUBLIC Threads::Threads)

# The net built into the engine (DESIGN.md, "NNUE in the search"): its bytes
# become a C++ array at configure time, reconfigured when the file changes.
# engine_net has it, engine_net_none doesn't (NNUE::embedded() is nullptr);
# every binary links one of the two. Only the website's ply.wasm goes
# without, so the page doesn't grow before the net is in use there.
#
# PLY_NNUE_HIDDEN: the hidden layer's size, 256 in every shipped build; 128
# and 512 only for the hidden-size experiment, with PLY_NET set to a net of
# that size, or empty for a build with no embedded net (the tools that load
# a net from a file, before there is one to embed).
#
# PLY_NNUE_BUCKETS: king buckets, 1 in every shipped build; 4 only for
# experiment 3 (DESIGN.md), with PLY_NET a 4-bucket net or empty.
set(PLY_NNUE_HIDDEN 256 CACHE STRING "NNUE hidden layer size (256; 128 or 512 for experiments)")
set(PLY_NNUE_BUCKETS 1 CACHE STRING "NNUE king buckets (1; 4 for experiment 3)")
target_compile_definitions(engine_core PUBLIC PLY_NNUE_HIDDEN=${PLY_NNUE_HIDDEN} PLY_NNUE_BUCKETS=${PLY_NNUE_BUCKETS})
math(EXPR PLY_NET_EXPECTED "8 + 6 * 4 + (768 * ${PLY_NNUE_BUCKETS} * ${PLY_NNUE_HIDDEN} + 3 * ${PLY_NNUE_HIDDEN}) * 2 + 4")  # NNUE::kFileBytes
set(PLY_NET "${CMAKE_CURRENT_SOURCE_DIR}/nets/ply-432d1a6d.nnue" CACHE FILEPATH "The embedded NNUE net (empty: none)")
if(PLY_NET)
file(SIZE "${PLY_NET}" PLY_NET_SIZE)
if(NOT PLY_NET_SIZE EQUAL PLY_NET_EXPECTED)
    message(FATAL_ERROR "${PLY_NET} is ${PLY_NET_SIZE} bytes, not a ${PLY_NNUE_BUCKETS}-bucket 768x${PLY_NNUE_HIDDEN} Ply net (${PLY_NET_EXPECTED}); set PLY_NET to one, or to \"\" for no embedded net")
endif()
file(READ "${PLY_NET}" PLY_NET_HEX HEX)
string(REGEX REPLACE "([0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f])" "\\1\n" PLY_NET_HEX "${PLY_NET_HEX}")
string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," PLY_NET_BYTES "${PLY_NET_HEX}")
get_filename_component(PLY_NET_NAME "${PLY_NET}" NAME)
configure_file(src/net_embedded.cpp.in "${CMAKE_CURRENT_BINARY_DIR}/net_embedded.cpp" @ONLY)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${PLY_NET}")
add_library(engine_net STATIC "${CMAKE_CURRENT_BINARY_DIR}/net_embedded.cpp")
else()
add_library(engine_net STATIC src/net_none.cpp)
endif()
add_library(engine_net_none STATIC src/net_none.cpp)
if(ANDROID)
    set_target_properties(engine_net PROPERTIES POSITION_INDEPENDENT_CODE ON)
endif()
if(NOT EMSCRIPTEN)
    target_link_libraries(engine_core PUBLIC engine_net)
endif()

# Measuring the scalar NNUE speed on a machine with SIMD (LOG.md): no SIMD
# output layer and no auto-vectorized accumulator updates.
option(PLY_NNUE_SCALAR "NNUE without SIMD (speed measurements only)" OFF)
if(PLY_NNUE_SCALAR)
    target_compile_definitions(engine_core PUBLIC PLY_NNUE_FORCE_SCALAR)
    target_compile_options(engine_core PRIVATE -fno-tree-vectorize -fno-tree-slp-vectorize)
endif()
if(EMSCRIPTEN)
    # Hash 32 by default and at most (tt.h); bench keeps its own 64 MiB.
    target_compile_definitions(engine_core PUBLIC PLY_DEFAULT_HASH_MB=32 PLY_MAX_HASH_MB=32)

    # The engine for the web app: ply.js + ply.wasm, an ES module whose
    # default export creates the engine. The page's Web Worker
    # (web/engine/ply-worker.js) sends one UCI line per ply_command() call;
    # output arrives line by line through Module.print.
    add_executable(ply_wasm src/wasm_main.cpp)
    target_link_libraries(ply_wasm PRIVATE engine_core engine_net)
    set_target_properties(ply_wasm PROPERTIES OUTPUT_NAME ply SUFFIX ".js")
    target_link_options(ply_wasm PRIVATE
        -sMODULARIZE=1 -sEXPORT_ES6=1 -sEXPORT_NAME=createPly
        -sENVIRONMENT=web,worker,node
        -sEXPORTED_FUNCTIONS=_main,_ply_command
        -sEXPORTED_RUNTIME_METHODS=ccall)
endif()

if(ANDROID)
    # Ply for Android (DESIGN.md, "The Android app"): the same engine as a
    # shared library, libply.so, loaded by the app (android/) and driven
    # through JNI (src/android_main.cpp) one UCI line at a time, as the web
    # app's worker drives ply.wasm. Hash 32 MB by default, as on the web (the
    # levels behave the same), at most 256 (long analysis; Android kills
    # large apps in the background). Only this: no tests or tools here.
    set_target_properties(engine_core PROPERTIES POSITION_INDEPENDENT_CODE ON)
    target_compile_definitions(engine_core PUBLIC PLY_DEFAULT_HASH_MB=32 PLY_MAX_HASH_MB=256)
    # The debug APK only (android/app/build.gradle.kts): each search reports
    # how much of its thread's stack it used, and -fstack-usage writes every
    # function's frame size next to its object file (DESIGN.md, "The search
    # thread's stack").
    option(PLY_STACK_PROBE "Report the search thread's stack use" OFF)
    if(PLY_STACK_PROBE)
        target_compile_definitions(engine_core PRIVATE PLY_STACK_PROBE)
        target_compile_options(engine_core PRIVATE -fstack-usage)
    endif()
    add_library(ply SHARED src/android_main.cpp)
    target_link_libraries(ply PRIVATE engine_core)
    return()
endif()

add_executable(perft_divide src/main.cpp)
target_link_libraries(perft_divide PRIVATE engine_core)

# The actual UCI engine binary -- what a GUI (Cute Chess, etc.) launches.
add_executable(uci_engine src/uci_main.cpp)
target_link_libraries(uci_engine PRIVATE engine_core)

# Offline magic-number search (Week 7) -- not linked into engine_core, and
# its output (engine/src/magic_numbers.h) is committed rather than
# regenerated at build time, so the engine's magic numbers stay fixed
# unless someone deliberately reruns this and pastes in new ones.
add_executable(magic_finder tools/magic_finder.cpp src/types.cpp)

# Offline bench-position search (see engine/src/bench_positions.h) --
# same reasoning as magic_finder: run once, paste the output in, fixed
# from then on so bench numbers compare release to release.
add_executable(bench_position_finder tools/bench_position_finder.cpp)
target_link_libraries(bench_position_finder PRIVATE engine_core)

# Offline opening-book generator (see tools/openings.epd) -- run once,
# paste the output in, same reasoning as the two tools above.
add_executable(opening_book_generator tools/opening_book_generator.cpp)
target_link_libraries(opening_book_generator PRIVATE engine_core)

# Benchmark/bisection tool, not a correctness test: prints nps per depth
# (used for the mailbox-vs-bitboard comparison in DESIGN.md/LOG.md) and
# supports perft_divide for tracking a movegen bug down to one root move.
# The actual pass/fail perft correctness checks are the PerftFast/PerftSlow
# GoogleTest suites below.
add_executable(perft_test tests/perft_test.cpp)
target_link_libraries(perft_test PRIVATE engine_core)

include(FetchContent)
FetchContent_Declare(
    googletest
    GIT_REPOSITORY https://github.com/google/googletest.git
    GIT_TAG v1.15.2
)
# Match the parent project's runtime/exception settings on MSVC.
set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(googletest)
# Our -Werror is for our code: newer compilers (Emscripten 7.0.3's clang:
# -Wcharacter-conversion in gtest-printers.h) warn inside googletest itself.
foreach(t gtest gtest_main gmock gmock_main)
    if(TARGET ${t})
        target_compile_options(${t} PRIVATE -Wno-error)
    endif()
endforeach()

add_executable(unit_tests
    tests/sanity_test.cpp
    tests/special_rules_test.cpp
    tests/fen_test.cpp
    tests/castling_test.cpp
    tests/perft_gtest.cpp
    tests/bitboard_perft_gtest.cpp
    tests/bitboard_special_rules_test.cpp
    tests/search_test.cpp
    tests/see_test.cpp
    tests/eval_test.cpp
    tests/legalmoves_test.cpp
    tests/san_test.cpp
    tests/fromsan_test.cpp
    tests/packed_test.cpp
    tests/nnue_test.cpp
    tests/nnue_search_test.cpp
    tests/human_pgn_test.cpp
)
target_link_libraries(unit_tests PRIVATE engine_core human_pgn GTest::gtest_main)
if(EMSCRIPTEN)
    target_link_libraries(unit_tests PRIVATE engine_net)
endif()

include(GoogleTest)
if(EMSCRIPTEN)
    # The test binaries are .js files run by node: list their tests when
    # ctest runs, not as a build step (CI runs them directly with node).
    set(CMAKE_GTEST_DISCOVER_TESTS_DISCOVERY_MODE PRE_TEST)
endif()
gtest_discover_tests(unit_tests)

# Separate binary (not just a separate TEST suite) so its CTest entries can
# be labeled "slow" as a group: ctest -LE slow (what CI runs) skips all of
# them, ctest -L slow (local only, ~1 min) runs only these.
add_executable(perft_slow_tests
    tests/perft_slow_gtest.cpp
    tests/bitboard_perft_slow_gtest.cpp
    tests/bitboard_differential_test.cpp
    tests/search_differential_test.cpp
    tests/search_game_positions_test.cpp
)
target_link_libraries(perft_slow_tests PRIVATE engine_core GTest::gtest_main)
# Real-game positions for search_game_positions_test.cpp.
target_compile_definitions(perft_slow_tests PRIVATE
    TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/data")
gtest_discover_tests(perft_slow_tests PROPERTIES LABELS "slow" TIMEOUT 300)

# Texel tuning (Week 15, DESIGN.md): reduces positions to their eval terms
# once, so the tuner (tools/texel/) never calls the engine again.
add_executable(texel_extract tools/texel_extract.cpp)
target_link_libraries(texel_extract PRIVATE engine_core)

# NNUE training data (Phase 4, DESIGN.md): self-play shards of 32-byte
# records (src/packed.h), run by tools/nnue/datagen.py.
add_executable(datagen tools/datagen.cpp)
target_link_libraries(datagen PRIVATE engine_core)

# Evaluates records with a net file, for the Python comparisons
# (tools/nnue/test_export.py, compare.py).
add_executable(nnue_eval tools/nnue_eval.cpp)
target_link_libraries(nnue_eval PRIVATE engine_core)

# Human-move data from Lichess PGNs (Phase 5, DESIGN.md): the PGN reader
# and filters (a library, for the tool and the unit tests) and the tool.
add_library(human_pgn STATIC tools/human_pgn.cpp tools/human_prep.cpp)
target_include_directories(human_pgn PUBLIC tools)
target_link_libraries(human_pgn PUBLIC engine_core)
add_executable(human_extract tools/human_extract.cpp)
target_link_libraries(human_extract PRIVATE human_pgn)
add_executable(human_prep tools/human_prep_main.cpp)
target_link_libraries(human_prep PRIVATE human_pgn)

# The two evals' scales side by side, for the search's margins (LOG.md).
add_executable(eval_scale tools/eval_scale.cpp)
target_link_libraries(eval_scale PRIVATE engine_core)
