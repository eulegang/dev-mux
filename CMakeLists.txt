cmake_minimum_required(VERSION 3.16)
project(dev-mux VERSION 0.1.0 LANGUAGES C)

set(CMAKE_C_STANDARD 23)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(DEV_MUX_ENABLE_CLANG_TIDY "Run clang-tidy during the build" ON)
if(DEV_MUX_ENABLE_CLANG_TIDY)
    find_program(CLANG_TIDY_EXECUTABLE NAMES clang-tidy)
    if(NOT CLANG_TIDY_EXECUTABLE)
        message(FATAL_ERROR "Install clang-tidy, set CLANG_TIDY_EXECUTABLE, or configure with -DDEV_MUX_ENABLE_CLANG_TIDY=OFF")
    endif()
    set(CMAKE_C_CLANG_TIDY "${CLANG_TIDY_EXECUTABLE}")
    set(CMAKE_CXX_CLANG_TIDY "${CLANG_TIDY_EXECUTABLE}")
endif()

add_compile_options(
    "$<$<COMPILE_LANGUAGE:C,CXX>:SHELL:-include \"${CMAKE_CURRENT_SOURCE_DIR}/src/prelude.h\">"
)

find_package(PkgConfig REQUIRED)
pkg_check_modules(LIBUV REQUIRED IMPORTED_TARGET libuv)
pkg_check_modules(LIBGIT2 REQUIRED IMPORTED_TARGET libgit2)
pkg_check_modules(LUA REQUIRED IMPORTED_TARGET lua)

add_executable(
	dev-mux

	src/main.c 
	src/cli.c
	src/alloc.c

	src/protocol/protocol.c

	src/server/server.c
	src/server/runtime.c
	src/server/handle.c
	src/server/pty.c
	src/server/state.c
	src/server/session.c

	src/client/client.c
	src/client/config.c
	src/client/keycode.c
	src/client/terminal.c
	src/client/runtime.c
)

target_link_libraries(dev-mux PRIVATE PkgConfig::LIBUV PkgConfig::LIBGIT2 PkgConfig::LUA)
target_include_directories(dev-mux PRIVATE src/)

if(APPLE)
    target_compile_definitions(dev-mux PRIVATE _DARWIN_C_SOURCE)
else()
    target_compile_definitions(dev-mux PRIVATE _DEFAULT_SOURCE)
endif()
target_compile_options(dev-mux PRIVATE -Wall -Wextra -Wpedantic)

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_link_libraries(dev-mux PRIVATE util)
endif()

include(CTest)
if(BUILD_TESTING)
    enable_language(CXX)
    set(CMAKE_CXX_STANDARD 17)
    set(CMAKE_CXX_STANDARD_REQUIRED ON)
    find_package(GTest REQUIRED)

    add_executable(protocol_test tests/protocol_test.cpp src/protocol/protocol.c)
    target_include_directories(protocol_test PRIVATE src)
    target_link_libraries(protocol_test PRIVATE GTest::gtest_main PkgConfig::LIBUV)
    add_test(NAME protocol_test COMMAND protocol_test)

    add_executable(config_test tests/config_test.cpp src/client/config.c src/client/keycode.c)
    target_link_libraries(config_test PRIVATE GTest::gtest_main PkgConfig::LUA PkgConfig::LIBUV)
    add_test(NAME config_test COMMAND config_test)

    add_executable(keycode_test tests/keycode_test.cpp src/client/keycode.c)
    target_include_directories(keycode_test PRIVATE src)
    target_link_libraries(keycode_test PRIVATE GTest::gtest_main)
    add_test(NAME keycode_test COMMAND keycode_test)

    add_executable(alloc_test tests/alloc_test.cpp src/alloc.c)
    target_include_directories(alloc_test PRIVATE src)
    target_link_libraries(alloc_test PRIVATE GTest::gtest_main PkgConfig::LIBUV)
    if(APPLE)
        target_compile_definitions(alloc_test PRIVATE _DARWIN_C_SOURCE)
    else()
        target_compile_definitions(alloc_test PRIVATE _DEFAULT_SOURCE)
    endif()
    add_test(NAME alloc_test COMMAND alloc_test)

    add_executable(pty_test tests/pty_test.cpp src/server/pty.c)
    add_executable(session_test tests/session_test.cpp src/server/session.c src/server/pty.c src/alloc.c)
    target_link_libraries(session_test PRIVATE PkgConfig::LIBGIT2)

    foreach(test_target IN ITEMS pty_test session_test)
        target_include_directories(${test_target} PRIVATE src)
        target_compile_definitions(${test_target} PRIVATE
            PTY_TEST_ZDOTDIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/pty")
        target_link_libraries(${test_target} PRIVATE GTest::gtest_main PkgConfig::LIBUV)
        if(APPLE)
            target_compile_definitions(${test_target} PRIVATE _DARWIN_C_SOURCE)
        else()
            target_compile_definitions(${test_target} PRIVATE _DEFAULT_SOURCE)
        endif()
        if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
            target_link_libraries(${test_target} PRIVATE util)
        endif()
        add_test(NAME ${test_target} COMMAND ${test_target})
        set_tests_properties(${test_target} PROPERTIES TIMEOUT 10)
    endforeach()
endif()
