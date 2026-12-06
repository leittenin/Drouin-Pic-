cmake_minimum_required(VERSION 3.22.1)
project(drouinpic CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Portable engine core, shared with the host unit tests.
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../../../../engine ${CMAKE_BINARY_DIR}/engine)

add_library(drouinpic SHARED
    engine_jni.cpp
    gl_renderer.cpp
)
target_compile_options(drouinpic PRIVATE -Wall -O2)
target_link_libraries(drouinpic PRIVATE drouin_engine GLESv3 log android)
