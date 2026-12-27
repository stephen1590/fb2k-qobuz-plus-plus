# Native tests for the parts of the plugin that need neither Windows nor foobar2000.
#   cmake -S tests -B build-tests && cmake --build build-tests && ctest --test-dir build-tests
cmake_minimum_required(VERSION 3.18)
project(foo_qobuz_tests CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

include(../cmake/nlohmann_json.cmake)
FetchContent_Declare(doctest
    URL https://raw.githubusercontent.com/doctest/doctest/v2.5.3/doctest/doctest.h
    URL_HASH SHA256=cfd518a3ef90f67e1f3ba514df23fb3627437de1a2feeba78cf5062a40021421
    SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../.deps/doctest"
    DOWNLOAD_NO_EXTRACT TRUE)
FetchContent_MakeAvailable(doctest)

add_executable(foo_qobuz_tests search_tests.cpp)
target_include_directories(foo_qobuz_tests PRIVATE ../src ../.deps)

enable_testing()
add_test(NAME search COMMAND foo_qobuz_tests)
