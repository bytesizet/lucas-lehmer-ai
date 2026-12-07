cmake_minimum_required(VERSION 3.20)
project(mersenne_llv VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(MSVC)
    add_compile_options(/W4 /O2)
else()
    add_compile_options(-Wall -Wextra)
    if(NOT CMAKE_BUILD_TYPE)
        set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
    endif()
endif()

# GMP dependency
get_filename_component(_llv_cxx_bin_dir "${CMAKE_CXX_COMPILER}" DIRECTORY)
get_filename_component(_llv_cxx_prefix "${_llv_cxx_bin_dir}" DIRECTORY)

find_path(GMP_INCLUDE_DIR NAMES gmp.h HINTS "${_llv_cxx_prefix}/include")
find_library(GMP_LIBRARY NAMES gmp libgmp HINTS "${_llv_cxx_prefix}/lib")

if(NOT GMP_INCLUDE_DIR OR NOT GMP_LIBRARY)
    message(FATAL_ERROR
        "GMP not found (GMP_INCLUDE_DIR=${GMP_INCLUDE_DIR}, GMP_LIBRARY=${GMP_LIBRARY}). "
        "Configure with -DCMAKE_TOOLCHAIN_FILE=<vcpkg-root>/scripts/buildsystems/vcpkg.cmake "
        "or install GMP development headers and library on your system search path.")
endif()

add_library(gmp::gmp UNKNOWN IMPORTED)
set_target_properties(gmp::gmp PROPERTIES
    IMPORTED_LOCATION "${GMP_LIBRARY}"
    INTERFACE_INCLUDE_DIRECTORIES "${GMP_INCLUDE_DIR}"
)

# Core library
add_library(llv_core STATIC
    src/preflight/preflight.cpp
    src/engine/gmp_backend.cpp
    src/engine/scalar_ntt_backend.cpp
    src/engine/avx_ntt_backend.cpp
    src/engine/proth_ntt_backend.cpp
    src/checkpoint/checkpoint.cpp
    src/integrity/gerbicz_li.cpp
)

target_include_directories(llv_core PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)

target_link_libraries(llv_core PUBLIC gmp::gmp)

# CLI executable
add_executable(llv
    src/cli/main.cpp
)
target_link_libraries(llv PRIVATE llv_core)

# Testing
enable_testing()

foreach(test_name IN ITEMS
    test_preflight
    test_goldilocks
    test_proth448
    test_proth832
    test_scalar_ll
    test_gmp_ll
    test_transpose
    test_avx_ll
    test_proth448_ll
    test_proth832_ll
    test_checkpoint
    test_gerbicz_li)
    add_executable(${test_name} tests/${test_name}.cpp)
    target_link_libraries(${test_name} PRIVATE llv_core)
    target_include_directories(${test_name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/tests)
    add_test(NAME ${test_name} COMMAND ${test_name})
endforeach()

add_executable(test_cli_integration tests/test_cli_integration.cpp)
target_include_directories(test_cli_integration PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/tests)
add_test(NAME test_cli_integration COMMAND test_cli_integration $<TARGET_FILE:llv>)
