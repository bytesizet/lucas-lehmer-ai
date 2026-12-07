cmake_minimum_required(VERSION 3.20)
project(llv VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

option(LLV_NATIVE_OPT "Enable -march=native optimizations" OFF)

add_library(llv_core STATIC
    src/goldilocks.cpp
    src/ntt_engine.cpp
    src/checkpoint.cpp
    src/platform.cpp
    src/runner.cpp
)

target_include_directories(llv_core PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)

if(MSVC)
    target_compile_options(llv_core PRIVATE /W4 /O2)
    if(LLV_NATIVE_OPT)
        target_compile_options(llv_core PRIVATE /arch:AVX2)
    endif()
else()
    target_compile_options(llv_core PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(llv_core PRIVATE $<$<CONFIG:Release>:-O3>)
    if(LLV_NATIVE_OPT)
        target_compile_options(llv_core PRIVATE -march=native)
    endif()
endif()

find_package(Threads REQUIRED)
target_link_libraries(llv_core PUBLIC Threads::Threads)

add_executable(llv src/main.cpp)
target_link_libraries(llv PRIVATE llv_core)
if(NOT MSVC)
    target_compile_options(llv PRIVATE -Wall -Wextra -Wpedantic $<$<CONFIG:Release>:-O3>)
endif()

enable_testing()
add_executable(llv_tests tests/test_llv.cpp)
target_link_libraries(llv_tests PRIVATE llv_core)
if(NOT MSVC)
    target_compile_options(llv_tests PRIVATE -Wall -Wextra -Wpedantic $<$<CONFIG:Release>:-O3>)
endif()

add_test(NAME llv_unit_tests COMMAND llv_tests)
