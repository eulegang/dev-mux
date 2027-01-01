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

option(DEV_MUX_ENABLE_SANITIZERS "Enable AddressSanitizer and UndefinedBehaviorSanitizer" OFF)
if(DEV_MUX_ENABLE_SANITIZERS)
    # Instrument the libraries under test as well as the test executables.
    add_compile_options(-fsanitize=address,undefined -fno-sanitize-recover=undefined -fno-omit-frame-pointer)
    add_link_options(-fsanitize=address,undefined)
endif()

find_package(PkgConfig REQUIRED)
pkg_check_modules(LIBUV REQUIRED IMPORTED_TARGET libuv)
pkg_check_modules(LIBGIT2 REQUIRED IMPORTED_TARGET libgit2)
pkg_check_modules(LUA REQUIRED IMPORTED_TARGET lua)
pkg_check_modules(GHOSTTY REQUIRED IMPORTED_TARGET libghostty-vt)

add_library(dalloc STATIC
    src/dalloc/alloc.c
    src/dalloc/ring.c
    src/dalloc/arena.c
)
target_include_directories(dalloc PUBLIC src)
target_link_libraries(dalloc PUBLIC PkgConfig::LIBUV)
if(APPLE)
    target_compile_definitions(dalloc PRIVATE _DARWIN_C_SOURCE)
else()
    target_compile_definitions(dalloc PRIVATE _DEFAULT_SOURCE)
endif()
target_compile_options(dalloc PRIVATE -Wall -Wextra -Wpedantic)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_link_libraries(dalloc PRIVATE rt)
endif()

add_library(termina STATIC
    src/termina/pty.c
    src/termina/screen.c
)
target_include_directories(termina PUBLIC src)
target_link_libraries(termina PUBLIC PkgConfig::LIBUV PkgConfig::GHOSTTY PRIVATE dalloc)
if(APPLE)
    target_compile_definitions(termina PRIVATE _DARWIN_C_SOURCE)
else()
    target_compile_definitions(termina PRIVATE _DEFAULT_SOURCE)
endif()
target_compile_options(termina PRIVATE -Wall -Wextra -Wpedantic)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_link_libraries(termina PRIVATE util)
endif()

add_library(protocol STATIC src/protocol/protocol.c)
target_include_directories(protocol PUBLIC src)
target_link_libraries(protocol PUBLIC PkgConfig::LIBUV)
if(APPLE)
    target_compile_definitions(protocol PRIVATE _DARWIN_C_SOURCE)
else()
    target_compile_definitions(protocol PRIVATE _DEFAULT_SOURCE)
endif()
target_compile_options(protocol PRIVATE -Wall -Wextra -Wpedantic)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_link_libraries(protocol PRIVATE rt)
endif()

add_executable(
	dev-mux

	src/main.c 
	src/cli.c

	src/server/server.c
	src/server/runtime.c
	src/server/handle.c
	src/server/state.c
	src/server/session.c

	src/client/client.c
	src/client/term.c
	src/client/render.c
	src/client/conn.c
	src/client/config.c
	src/client/keycode.c
	src/client/runtime.c
)

target_link_libraries(dev-mux PRIVATE termina dalloc protocol PkgConfig::LIBUV PkgConfig::LIBGIT2 PkgConfig::LUA)
target_include_directories(dev-mux PRIVATE src/)

if(APPLE)
    target_compile_definitions(dev-mux PRIVATE _DARWIN_C_SOURCE)
else()
    target_compile_definitions(dev-mux PRIVATE _DEFAULT_SOURCE)
endif()
target_compile_options(dev-mux PRIVATE -Wall -Wextra -Wpedantic)

find_package(Doxygen QUIET OPTIONAL_COMPONENTS dot)
if(Doxygen_FOUND)
    set(DOXYGEN_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/docs")
    set(DOXYGEN_OPTIMIZE_OUTPUT_FOR_C YES)
    set(DOXYGEN_EXTRACT_ALL YES)
    set(DOXYGEN_USE_MDFILE_AS_MAINPAGE "${CMAKE_CURRENT_SOURCE_DIR}/README.md")
    doxygen_add_docs(docs "${CMAKE_CURRENT_SOURCE_DIR}/src" "${CMAKE_CURRENT_SOURCE_DIR}/README.md"
        ALL
        COMMENT "Generating dev-mux source documentation")
endif()

include(CTest)
if(BUILD_TESTING)
    enable_language(CXX)
    set(CMAKE_CXX_STANDARD 17)
    set(CMAKE_CXX_STANDARD_REQUIRED ON)
    find_package(GTest REQUIRED)

    add_executable(protocol_test tests/protocol_test.cpp)
    target_link_libraries(protocol_test PRIVATE GTest::gtest_main protocol)
    add_test(NAME protocol_test COMMAND protocol_test)

    add_executable(config_test tests/config_test.cpp src/client/config.c src/client/keycode.c)
    target_link_libraries(config_test PRIVATE GTest::gtest_main PkgConfig::LUA PkgConfig::LIBUV)
    add_test(NAME config_test COMMAND config_test)

    add_executable(keycode_test tests/keycode_test.cpp src/client/keycode.c)
    target_include_directories(keycode_test PRIVATE src)
    target_link_libraries(keycode_test PRIVATE GTest::gtest_main)
    add_test(NAME keycode_test COMMAND keycode_test)

    add_executable(alloc_test tests/alloc_test.cpp)
    target_link_libraries(alloc_test PRIVATE GTest::gtest_main dalloc)
    add_test(NAME alloc_test COMMAND alloc_test)

    add_executable(ring_test tests/ring_test.cpp)
    target_link_libraries(ring_test PRIVATE GTest::gtest_main dalloc)
    add_test(NAME ring_test COMMAND ring_test)

    add_executable(arena_test tests/arena_test.cpp)
    target_link_libraries(arena_test PRIVATE GTest::gtest_main dalloc)
    add_test(NAME arena_test COMMAND arena_test)

    add_executable(pty_test tests/pty_test.cpp)
    add_executable(session_test tests/session_test.cpp src/server/session.c)

    foreach(test_target IN ITEMS pty_test session_test)
        target_include_directories(${test_target} PRIVATE src)
        target_compile_definitions(${test_target} PRIVATE
            PTY_TEST_ZDOTDIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/pty")
        target_link_libraries(${test_target} PRIVATE GTest::gtest_main termina)
        if(APPLE)
            target_compile_definitions(${test_target} PRIVATE _DARWIN_C_SOURCE)
        else()
            target_compile_definitions(${test_target} PRIVATE _DEFAULT_SOURCE)
        endif()
        add_test(NAME ${test_target} COMMAND ${test_target})
        set_tests_properties(${test_target} PROPERTIES TIMEOUT 10)
    endforeach()
    target_link_libraries(session_test PRIVATE dalloc protocol PkgConfig::LIBGIT2)
endif()
