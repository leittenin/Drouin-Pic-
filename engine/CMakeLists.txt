cmake_minimum_required(VERSION 3.18)
project(drouin_engine CXX)

# Portable engine core: no Android, no GPU. Built into the app through
# app/src/main/cpp/CMakeLists.txt and, on the host, for unit tests and benchmarks.

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(ZLIB REQUIRED)

add_library(drouin_engine STATIC
    src/layer.cpp
    src/history.cpp
    src/stroke.cpp
    src/document.cpp
    src/paint.cpp
    src/composite.cpp
    src/selection.cpp
    src/transform.cpp
    src/liquify.cpp
    src/preview.cpp
    src/export.cpp
    src/fill.cpp
    src/view.cpp
    src/fileio.cpp
    src/anim.cpp
    src/gif.cpp
    src/shapefit.cpp
    src/tip.cpp
    src/abr.cpp
    src/comics.cpp
)
target_include_directories(drouin_engine PUBLIC include)
target_link_libraries(drouin_engine PUBLIC ZLIB::ZLIB)
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
    target_compile_options(drouin_engine PRIVATE -Wall -Wextra -O2)
endif()

option(DROUIN_BUILD_TESTS "Build engine unit tests" OFF)
if(DROUIN_BUILD_TESTS)
    enable_testing()
    add_executable(engine_tests tests/engine_tests.cpp)
    target_link_libraries(engine_tests PRIVATE drouin_engine)
    add_test(NAME engine_tests COMMAND engine_tests)
    add_executable(engine_fuzz tests/fuzz.cpp)
    target_link_libraries(engine_fuzz PRIVATE drouin_engine)
endif()
