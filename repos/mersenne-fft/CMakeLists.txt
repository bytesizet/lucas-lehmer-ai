cmake_minimum_required(VERSION 3.20)
project(llv LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(Threads REQUIRED)

add_library(llv_core INTERFACE)
target_include_directories(llv_core INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(llv_core INTERFACE Threads::Threads)

if(MSVC)
    target_compile_options(llv_core INTERFACE /O2 /arch:AVX2 /fp:contract /W4 /EHsc)
else()
    target_compile_options(llv_core INTERFACE
        -O3
        -march=native
        -fno-math-errno
        -ffp-contract=fast
        -Wall
        -Wextra
    )
endif()

add_executable(llv src/main.cpp)
target_link_libraries(llv PRIVATE llv_core)

enable_testing()
add_executable(test_llv tests/test_llv.cpp)
target_link_libraries(test_llv PRIVATE llv_core)
add_test(NAME test_llv COMMAND test_llv)
