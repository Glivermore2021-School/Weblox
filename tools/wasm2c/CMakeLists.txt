# The engine generator, built from the pinned official WABT release tarball.
#
# This is deliberately a separate project: the host build never needs wasm2c,
# and generation runs once per client update.  The source is the WABT release
# tarball already pinned for deps/wabt/ (WABT_VERSION + WABT_SOURCE_SHA256),
# with tools/patches/*.patch applied by FetchContent's PATCH_COMMAND.
#
#   cmake -S tools/wasm2c -B build-wasm2c -DCMAKE_BUILD_TYPE=Release \
#         -DWEBLOX_WASM=/path/to/WebClient.wasm
#   cmake --build build-wasm2c --target generate -j
#
# `--target wasm2c` builds only the generator, without generating anything.

cmake_minimum_required(VERSION 3.20)
project(weblox_wasm2c LANGUAGES C CXX)

set(WEBLOX_ROOT "${CMAKE_CURRENT_LIST_DIR}/../..")
set(PINS "${WEBLOX_ROOT}/deps/pins.env")
if(NOT EXISTS "${PINS}")
  message(FATAL_ERROR "deps/pins.env not found at ${PINS}")
endif()
file(STRINGS "${PINS}" PIN_LINES)
foreach(line IN LISTS PIN_LINES)
  if(line MATCHES "^([A-Z0-9_]+)=(.*)$")
    set(PIN_${CMAKE_MATCH_1} "${CMAKE_MATCH_2}")
  endif()
endforeach()

if(NOT PIN_WABT_VERSION)
  message(FATAL_ERROR "deps/pins.env has no WABT_VERSION")
endif()
if(NOT PIN_WABT_SOURCE_SHA256)
  message(FATAL_ERROR "deps/pins.env has no WABT_SOURCE_SHA256")
endif()

# The release asset, not the codeload tag archive: the tarball hash pinned in
# deps/pins.env was measured on this URL (7,568,944 B for 1.0.42).
set(WABT_TARBALL
  "https://github.com/WebAssembly/wabt/releases/download/${PIN_WABT_VERSION}/wabt-${PIN_WABT_VERSION}.tar.xz")

include(FetchContent)
find_package(Python3 COMPONENTS Interpreter REQUIRED)

set(BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(WABT_INSTALL_RULES OFF CACHE BOOL "" FORCE)
set(WITH_WASI OFF CACHE BOOL "" FORCE)

FetchContent_Declare(wabt
  URL "${WABT_TARBALL}"
  URL_HASH "SHA256=${PIN_WABT_SOURCE_SHA256}"
  PATCH_COMMAND "${Python3_EXECUTABLE}"
                "${WEBLOX_ROOT}/tools/apply_patches.py"
                "<SOURCE_DIR>" "${WEBLOX_ROOT}/tools/patches"
  UPDATE_COMMAND "")
FetchContent_MakeAvailable(wabt)

if(NOT TARGET wasm2c)
  message(FATAL_ERROR "WABT ${PIN_WABT_VERSION} did not define the wasm2c target")
endif()

set(WEBLOX_WASM "" CACHE FILEPATH "WebClient.wasm to translate")
set(WEBLOX_GENERATED_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated"
  CACHE PATH "directory for WC*.c / WC.h / WC-impl.h")

# The invocation is part of the pin: same flags as the published bundle.
if(WEBLOX_WASM)
  add_custom_target(generate
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${WEBLOX_GENERATED_DIR}"
    COMMAND "$<TARGET_FILE:wasm2c>"
            --enable-threads
            --no-debug-names
            --module-name=WebClient
            --num-outputs=32
            "${WEBLOX_WASM}"
            -o "${WEBLOX_GENERATED_DIR}/WC.c"
    DEPENDS wasm2c
    VERBATIM)
  message(STATUS "wasm2c ${PIN_WABT_VERSION} + ${CMAKE_CURRENT_LIST_DIR}/../patches; "
                 "generate -> ${WEBLOX_GENERATED_DIR}")
else()
  message(STATUS "wasm2c ${PIN_WABT_VERSION} ready; set WEBLOX_WASM to enable the generate target")
endif()
