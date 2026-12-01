cmake_minimum_required(VERSION 3.20)
project(weblox LANGUAGES C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

# ---------------------------------------------------------------------------
# Pins: the only source of truth for downloads.
# ---------------------------------------------------------------------------
set(PINS "${CMAKE_CURRENT_LIST_DIR}/deps/pins.env")
file(STRINGS "${PINS}" PIN_LINES)
foreach(line IN LISTS PIN_LINES)
  if(line MATCHES "^([A-Z0-9_]+)=(.*)$")
    set(PIN_${CMAKE_MATCH_1} "${CMAKE_MATCH_2}")
  endif()
endforeach()
if(NOT PIN_WASM_VERSION)
  message(FATAL_ERROR "deps/pins.env has no WASM_VERSION")
endif()
set(WEBLOX_RELEASE_BASE
  "https://github.com/kingdudely/Weblox/releases/download/${PIN_WASM_VERSION}")

set(WEBLOX_ENGINE_MODE "prebuilt" CACHE STRING "prebuilt shared library or generated C source")
set_property(CACHE WEBLOX_ENGINE_MODE PROPERTY STRINGS prebuilt source)
# A source-mode build is only a validation gate; O0 keeps it fast.  Shipped
# bundles are built at O3 by build-engine.yml and are selected by name below,
# not with this variable.
set(WEBLOX_ENGINE_OPT "O0" CACHE STRING "optimization for locally compiled generated C")
set_property(CACHE WEBLOX_ENGINE_OPT PROPERTY STRINGS O0 O1 O2 O3)
set(WEBLOX_STACK_DEPTH "4096" CACHE STRING "WABT wasm call-stack depth limit")

# Static is the supported shape: one artifact per platform, no export table and
# therefore no PE 65,535-symbol ceiling, no DLL search path to get wrong.
# `shared` keeps the legacy bundles usable while they are still published.
set(WEBLOX_ENGINE_LINKAGE "static" CACHE STRING "static archive or shared library")
set_property(CACHE WEBLOX_ENGINE_LINKAGE PROPERTY STRINGS static shared)

# The archive is pinned per opt level by name (`...-static-o3`).  Only O3 is
# pinned: the published `-o0` set carries a different WC.h (112c40e4… against
# the pinned d44188d6…), so it is a different generation and cannot be used for
# an engine-vs-engine comparison.  A/B timing therefore runs as prebuilt O3
# against `-DWEBLOX_ENGINE_MODE=source -DWEBLOX_ENGINE_OPT=O0`, which compiles
# the same pinned generated C.  See docs/ENGINE.md, "Comparing engine builds".
if(WEBLOX_ENGINE_LINKAGE STREQUAL "static")
  if(WIN32)
    set(BUNDLE engine-windows-x64-static-o3.tar.zst)
    set(BUNDLE_SHA ${PIN_ENGINE_WINDOWS_STATIC_SHA256})
    set(ENGINE_ARCHIVE lib/webloxengine.lib)
  elseif(APPLE)
    set(BUNDLE engine-macos-arm64-static-o3.tar.zst)
    set(BUNDLE_SHA ${PIN_ENGINE_MACOS_STATIC_SHA256})
    set(ENGINE_ARCHIVE lib/libwebloxengine.a)
  else()
    set(BUNDLE engine-linux-x64-static-o3.tar.zst)
    set(BUNDLE_SHA ${PIN_ENGINE_LINUX_STATIC_SHA256})
    set(ENGINE_ARCHIVE lib/libwebloxengine.a)
  endif()
elseif(WEBLOX_ENGINE_LINKAGE STREQUAL "shared")
  if(WIN32)
    set(BUNDLE engine-windows-x64.tar.zst)
    set(BUNDLE_SHA ${PIN_ENGINE_WINDOWS_SHA256})
    set(ENGINE_SHARED engine-windows-x64.dll)
    set(ENGINE_IMPLIB engine-windows-x64.lib)
  elseif(APPLE)
    set(BUNDLE engine-macos-arm64.tar.zst)
    set(BUNDLE_SHA ${PIN_ENGINE_MACOS_SHA256})
    set(ENGINE_SHARED engine-macos-arm64.dylib)
  else()
    set(BUNDLE engine-linux-x64.tar.zst)
    set(BUNDLE_SHA ${PIN_ENGINE_LINUX_SHA256})
    set(ENGINE_SHARED engine-linux-x64.so)
  endif()
else()
  message(FATAL_ERROR "WEBLOX_ENGINE_LINKAGE must be static or shared")
endif()

# ---------------------------------------------------------------------------
# Engine payload.
# ---------------------------------------------------------------------------
include(cmake/FetchAsset.cmake)
include(cmake/Dependencies.cmake)
find_package(Python3 COMPONENTS Interpreter REQUIRED)
set(WABT_DIR "${CMAKE_CURRENT_LIST_DIR}/deps/wabt")

# OPFS cache imports: implemented in opfs.c and must be excluded from stubs.
set(HTTP_SOURCES src/opfs.c)
set(IMPLEMENTED_FILE "${CMAKE_CURRENT_LIST_DIR}/tools/implemented.txt")
file(READ "${IMPLEMENTED_FILE}" IMPLEMENTED_TEXT0)
string(CONCAT OPFS_IMPORTS
  "0x5F_asyncjs_0x5Frbx_opfs_clear\n"
  "0x5F_asyncjs_0x5Frbx_opfs_contains\n"
  "0x5F_asyncjs_0x5Frbx_opfs_file_size\n"
  "0x5F_asyncjs_0x5Frbx_opfs_get\n"
  "0x5F_asyncjs_0x5Frbx_opfs_get_buffer\n"
  "0x5F_asyncjs_0x5Frbx_opfs_get_buffer_offset\n"
  "0x5F_asyncjs_0x5Frbx_opfs_get_offset\n"
  "0x5F_asyncjs_0x5Frbx_opfs_list\n"
  "0x5F_asyncjs_0x5Frbx_opfs_list_sized\n"
  "0x5F_asyncjs_0x5Frbx_opfs_open\n"
  "0x5F_asyncjs_0x5Frbx_opfs_remove\n"
  "0x5F_asyncjs_0x5Frbx_opfs_remove_batch\n"
  "0x5F_asyncjs_0x5Frbx_opfs_set\n"
  "rbx_opfs_close\n"
  "rbx_opfs_free\n"
  "rbx_opfs_install_helpers\n"
  "rbx_opfs_read_sync_if_cached\n")
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/implemented-opfs.txt"
  "${IMPLEMENTED_TEXT0}${OPFS_IMPORTS}")
set(IMPLEMENTED_FILE "${CMAKE_CURRENT_BINARY_DIR}/implemented-opfs.txt")
if(CURL_FOUND)
  list(APPEND HTTP_SOURCES src/http.c src/fetch.c src/fs.c)
  file(READ "${IMPLEMENTED_FILE}" IMPLEMENTED_TEXT)
  string(CONCAT HTTP_IMPORTS
    "emscripten_start_fetch\n"
    "emscripten_fetch_free\n"
    "0x5Femscripten_fetch_get_response_headers_length\n"
    "0x5Femscripten_fetch_get_response_headers\n"
    "js_fetch_file\n"
    "0x5F_syscall_getegid32\n"
    "0x5F_syscall_geteuid32\n"
    "0x5F_syscall_getgid32\n"
    "0x5F_syscall_getuid32\n")
  file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/implemented-host.txt"
    "${IMPLEMENTED_TEXT}${HTTP_IMPORTS}")
  set(IMPLEMENTED_FILE "${CMAKE_CURRENT_BINARY_DIR}/implemented-host.txt")

else()
  message(STATUS "libcurl not found; HTTP imports remain no-op stubs")
endif()

# yyjson is needed by both HTTP join patching and the VFS manifest parser.
set(YYJSON_DIR "${WEBLOX_ASSET_DIR}/yyjson")
if(NOT EXISTS "${YYJSON_DIR}/src/yyjson.c")
  set(yyjson_tar "${WEBLOX_ASSET_DIR}/yyjson.tar.gz")
  execute_process(COMMAND "${WEBLOX_CURL}" -fsSL --retry 5 --retry-all-errors
    -o "${yyjson_tar}"
    "https://github.com/ibireme/yyjson/archive/refs/tags/${PIN_YYJSON_VERSION}.tar.gz"
    RESULT_VARIABLE rc)
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "yyjson download failed (rc=${rc})")
  endif()
  file(SHA256 "${yyjson_tar}" have_sha)
  if(NOT have_sha STREQUAL PIN_YYJSON_SHA256)
    message(FATAL_ERROR "yyjson hash mismatch: ${have_sha}")
  endif()
  file(MAKE_DIRECTORY "${YYJSON_DIR}")
  execute_process(COMMAND "${CMAKE_COMMAND}" -E tar xzf "${yyjson_tar}"
    WORKING_DIRECTORY "${YYJSON_DIR}" RESULT_VARIABLE rc)
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "yyjson extract failed (rc=${rc})")
  endif()
  file(GLOB yyjson_root "${YYJSON_DIR}/yyjson-*")
  if(yyjson_root)
    file(GLOB yyjson_children "${yyjson_root}/*")
    file(COPY ${yyjson_children} DESTINATION "${YYJSON_DIR}")
    file(REMOVE_RECURSE ${yyjson_root})
  endif()
endif()
add_library(yyjson STATIC "${YYJSON_DIR}/src/yyjson.c")
target_include_directories(yyjson PUBLIC "${YYJSON_DIR}/src")

# Fibers, atomics and workers need SDL3 and minicoro.
set(FIBER_SOURCES "")
if(SDL3_FOUND)
  list(APPEND FIBER_SOURCES
    src/fibers.c src/atomics.c src/thread.c src/futex.c
    src/mailbox.c src/deferred.c)
  file(READ "${IMPLEMENTED_FILE}" IMPLEMENTED_TEXT2)
  string(CONCAT FIBER_IMPORTS
    "0x5F_asyncjs_0x5Fcreate_suspended_fiber_js\n"
    "0x5F_asyncjs_0x5Ffiber_transfer_js\n"
    "fiber_destroy_js\n"
    "0x5F_asyncjs_0x5FrbxFutexWaitMainJspi\n"
    "0x5F_pthread_create_js\n"
    "0x5Femscripten_init_main_thread_js\n"
    "0x5Femscripten_thread_cleanup\n"
    "0x5Femscripten_thread_mailbox_await\n"
    "0x5Femscripten_notify_mailbox_postmessage\n"
    "emscripten_async_call\n"
    "emscripten_unwind_to_js_event_loop\n"
    "emscripten_exit_with_live_runtime\n"
    "schedule_main_loop\n")
  file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/implemented-host2.txt"
    "${IMPLEMENTED_TEXT2}${FIBER_IMPORTS}")
  set(IMPLEMENTED_FILE "${CMAKE_CURRENT_BINARY_DIR}/implemented-host2.txt")
else()
  message(STATUS "SDL3 not found; fiber imports remain no-op stubs")
endif()

set(ENGINE_SRC "${CMAKE_BINARY_DIR}/engine")
file(MAKE_DIRECTORY "${ENGINE_SRC}")

if(WEBLOX_ENGINE_MODE STREQUAL "prebuilt")
  weblox_fetch_asset("${BUNDLE}" "${BUNDLE_SHA}" "${ENGINE_SRC}")
  weblox_fetch_asset(WC.h "${PIN_WC_H_SHA256}" "${ENGINE_SRC}")
  if(WEBLOX_ENGINE_LINKAGE STREQUAL "static")
    set(ENGINE_ARTIFACT "${ENGINE_ARCHIVE}")
  else()
    set(ENGINE_ARTIFACT "${ENGINE_SHARED}")
  endif()
  if(NOT EXISTS "${ENGINE_SRC}/${ENGINE_ARTIFACT}")
    message(FATAL_ERROR "engine bundle is missing ${ENGINE_ARTIFACT}")
  endif()
elseif(WEBLOX_ENGINE_MODE STREQUAL "source")
  weblox_fetch_asset(generated-c.tar.zst "${PIN_GENERATED_C_SHA256}" "${ENGINE_SRC}")
  file(GLOB GENERATED_C "${ENGINE_SRC}/WC_*.c")
  if(NOT GENERATED_C)
    message(FATAL_ERROR "generated-c.tar.zst contains no WC_*.c files")
  endif()
  # SIMDE supplies the wasm SIMD intrinsics used by the generated C.
  set(SIMDE_DIR "${WEBLOX_ASSET_DIR}/simde")
  if(NOT EXISTS "${SIMDE_DIR}/simde/wasm/simd128.h")
    set(simde_tar "${WEBLOX_ASSET_DIR}/simde.tar.gz")
    file(DOWNLOAD
      "https://github.com/simd-everywhere/simde/archive/refs/tags/v0.8.2.tar.gz"
      "${simde_tar}" EXPECTED_HASH SHA256=${PIN_SIMDE_SHA256}
      TLS_VERIFY ON TIMEOUT 600 STATUS status)
    list(GET status 0 code)
    if(NOT code EQUAL 0)
      message(FATAL_ERROR "SIMDE download failed: ${status}")
    endif()
    file(MAKE_DIRECTORY "${SIMDE_DIR}")
    execute_process(COMMAND "${CMAKE_COMMAND}" -E tar xzf "${simde_tar}"
      WORKING_DIRECTORY "${SIMDE_DIR}" RESULT_VARIABLE rc)
    if(NOT rc EQUAL 0)
      message(FATAL_ERROR "SIMDE extract failed (rc=${rc})")
    endif()
    file(GLOB simde_root "${SIMDE_DIR}/simde-*")
    if(simde_root)
      file(GLOB simde_children "${simde_root}/*")
      file(COPY ${simde_children} DESTINATION "${SIMDE_DIR}")
      file(REMOVE_RECURSE ${simde_root})
    endif()
  endif()
else()
  message(FATAL_ERROR "WEBLOX_ENGINE_MODE must be prebuilt or source")
endif()

# The old f807 WC-impl.h has no-op atomic wait/notify stubs; the overlay
# redirects them to src/atomics.c without touching the Release asset.  The new
# 1ef header declares wasm_rt_atomic_* and atomics.c implements them, so the
# overlay is a no-op for the new shape (it still provides --trap-trace).
if(WEBLOX_ENGINE_MODE STREQUAL "source")
  set(WC_IMPL "${ENGINE_SRC}/WC-impl.h")
  if(NOT EXISTS "${WC_IMPL}")
    message(FATAL_ERROR "generated-c bundle is missing WC-impl.h")
  endif()
  execute_process(
    COMMAND ${Python3_EXECUTABLE}
      "${CMAKE_CURRENT_LIST_DIR}/tools/make_overlay.py"
      "${WC_IMPL}" "${CMAKE_CURRENT_BINARY_DIR}/overlay"
    OUTPUT_VARIABLE ATOMIC_OVERLAY
    RESULT_VARIABLE rc
    ERROR_VARIABLE overlay_error)
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "make_overlay.py failed: ${overlay_error}")
  endif()
  string(STRIP "${ATOMIC_OVERLAY}" ATOMIC_OVERLAY)
  message(STATUS "atomic overlay: ${ATOMIC_OVERLAY}")
endif()

if(NOT EXISTS "${ENGINE_SRC}/WC.h")
  message(FATAL_ERROR "engine is missing WC.h")
endif()

# ---------------------------------------------------------------------------
# Import stubs generated from WC.h.  No import indices anywhere.
# ---------------------------------------------------------------------------
find_package(Python3 COMPONENTS Interpreter REQUIRED)
set(STUBS "${CMAKE_CURRENT_BINARY_DIR}/stubs.c")
execute_process(
  COMMAND ${Python3_EXECUTABLE}
    "${CMAKE_CURRENT_LIST_DIR}/tools/gen_stubs.py"
    "${ENGINE_SRC}/WC.h"
    "${IMPLEMENTED_FILE}"
  OUTPUT_FILE "${STUBS}"
  RESULT_VARIABLE rc)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "gen_stubs.py failed")
endif()
# OBJECT so the engine library's unresolved imports are always satisfied.
add_library(wc_stubs OBJECT "${STUBS}")
target_include_directories(wc_stubs PUBLIC "${ENGINE_SRC}" "${WABT_DIR}")

# ---------------------------------------------------------------------------
# WABT runtime: only needed where the engine library does not export it.
# ---------------------------------------------------------------------------
add_library(wc_runtime STATIC
  "${WABT_DIR}/wasm-rt-impl.c"
  "${WABT_DIR}/wasm-rt-mem-impl.c"
  "${WABT_DIR}/wasm-rt-exceptions-impl.c")
target_include_directories(wc_runtime PUBLIC "${WABT_DIR}")

if(WEBLOX_ENGINE_MODE STREQUAL "source")
  add_library(wc_generated STATIC ${GENERATED_C})
  target_include_directories(wc_generated PRIVATE
    "${ENGINE_SRC}" "${WABT_DIR}" "${SIMDE_DIR}")
  target_compile_definitions(wc_generated PRIVATE
    "WASM_RT_MAX_CALL_STACK_DEPTH=${WEBLOX_STACK_DEPTH}")
  target_compile_options(wc_generated PRIVATE
    -w "-${WEBLOX_ENGINE_OPT}" -ivfsoverlay "${ATOMIC_OVERLAY}")
endif()

# ---------------------------------------------------------------------------
# Host binary.
# ---------------------------------------------------------------------------
find_package(Threads REQUIRED)

add_executable(weblox
  src/main.c src/mem.c src/imports.c src/asm_const.c
  src/embind.c src/host_info.c src/prepare.c src/vfs.c
  ${HTTP_SOURCES} ${FIBER_SOURCES}
  src/window_sdl.c src/gl.c src/webgpu.c src/webtransport.c)
target_include_directories(weblox PRIVATE
  "${ENGINE_SRC}" "${WABT_DIR}" "${CMAKE_CURRENT_LIST_DIR}/src"
  "${CMAKE_CURRENT_LIST_DIR}/deps/minicoro")
# Dev builds find the committed asset list (data/meta.json) from any cwd,
# including ctest in the build directory.  Only used as a VFS fallback.
target_compile_definitions(weblox PRIVATE
  "WEBLOX_SOURCE_DIR=\"${CMAKE_CURRENT_LIST_DIR}\"")
target_link_libraries(weblox PRIVATE wc_stubs Threads::Threads yyjson)
if(NOT WIN32)
  target_link_libraries(weblox PRIVATE m)
endif()
if(SDL3_FOUND)
  target_compile_definitions(weblox PRIVATE WEBLOX_HAVE_SDL3=1)
  target_link_libraries(weblox PRIVATE ${WEBLOX_SDL3_LIB})
endif()
if(CURL_FOUND)
  target_compile_definitions(weblox PRIVATE WEBLOX_USE_HTTP=1)
  target_link_libraries(weblox PRIVATE ${WEBLOX_CURL_LIB})
endif()

# Optional native backends.  The WEBLOX_HAVE_* defines are set in
# cmake/Dependencies.cmake only when a real library is actually linked.
if(WEBLOX_HAVE_DAWN)
  target_compile_definitions(weblox PRIVATE WEBLOX_HAVE_DAWN=1)
  if(WEBLOX_HAVE_DAWN_SURFACE)
    target_compile_definitions(weblox PRIVATE WEBLOX_HAVE_DAWN_SURFACE=1)
  endif()
  target_include_directories(weblox PRIVATE "${WEBLOX_WEBGPU_HEADER}"
    "${WEBLOX_DAWN_INCLUDE_DIR}")
  target_link_libraries(weblox PRIVATE "${WEBLOX_WEBGPU_DAWN_LIB}")
endif()
if(WEBLOX_HAVE_NGHTTP3)
  target_compile_definitions(weblox PRIVATE WEBLOX_HAVE_NGHTTP3=1)
  target_include_directories(weblox PRIVATE ${WEBLOX_NGHTTP3_INCLUDE_DIRS})
  add_library(weblox_nghttp3 STATIC IMPORTED GLOBAL)
  set_target_properties(weblox_nghttp3 PROPERTIES
    IMPORTED_LOCATION "${WEBLOX_NGHTTP3_ARCHIVE}")
  target_link_libraries(weblox PRIVATE weblox_nghttp3)
endif()
if(WIN32 AND WEBLOX_HAVE_NGHTTP3)
  # Pinned builds are static; headers otherwise declare dllimport symbols.
  target_compile_definitions(weblox PRIVATE NGHTTP3_STATICLIB=1)
endif()
if(WIN32 AND WEBLOX_HAVE_NGTCP2)
  target_compile_definitions(weblox PRIVATE NGTCP2_STATICLIB=1)
endif()
if(WEBLOX_HAVE_NGTCP2)
  target_compile_definitions(weblox PRIVATE WEBLOX_HAVE_NGTCP2=1)
  target_include_directories(weblox PRIVATE ${WEBLOX_NGTCP2_INCLUDE_DIRS})
  add_library(weblox_ngtcp2 STATIC IMPORTED GLOBAL)
  set_target_properties(weblox_ngtcp2 PROPERTIES
    IMPORTED_LOCATION "${WEBLOX_NGTCP2_ARCHIVE}")
  target_link_libraries(weblox PRIVATE weblox_ngtcp2)
endif()
if(WEBLOX_HAVE_NGTCP2_TLS)
  target_compile_definitions(weblox PRIVATE WEBLOX_HAVE_NGTCP2_TLS=1)
  add_library(weblox_ngtcp2_crypto STATIC IMPORTED GLOBAL)
  set_target_properties(weblox_ngtcp2_crypto PROPERTIES
    IMPORTED_LOCATION "${WEBLOX_NGTCP2_CRYPTO_ARCHIVE}")
  target_link_libraries(weblox PRIVATE weblox_ngtcp2_crypto OpenSSL::SSL OpenSSL::Crypto)
endif()
if(WIN32 AND WEBLOX_HAVE_NGTCP2)
  target_link_libraries(weblox PRIVATE ws2_32)
endif()

if(WEBLOX_ENGINE_MODE STREQUAL "source")
  target_compile_definitions(weblox PRIVATE WEBLOX_SOURCE_MODE=1)
  target_link_libraries(weblox PRIVATE wc_generated wc_runtime)
elseif(WEBLOX_ENGINE_LINKAGE STREQUAL "static")
  # The archive carries the WABT runtime, so wc_runtime is deliberately not
  # linked here: the archive's rt-*.o would collide with it.
  #
  # Whole-archive is required rather than optional.  The host and the engine
  # call each other, and the engine reaches its own code through function
  # pointer tables that no undefined symbol points at; an ordinary archive
  # link would quietly drop those members and crash at the first indirect call.
  set(ENGINE_LIB "${ENGINE_SRC}/${ENGINE_ARCHIVE}")
  if(WIN32)
    target_link_options(weblox PRIVATE "-Wl,/STACK:8388608")
    # Must go through -Wl,: as a bare /WHOLEARCHIVE: the clang driver treats
    # the whole string as an input file and fails to open it.
    target_link_options(weblox PRIVATE "-Wl,/WHOLEARCHIVE:${ENGINE_LIB}")
  elseif(APPLE)
    target_link_libraries(weblox PRIVATE -Wl,-force_load,"${ENGINE_LIB}")
    # The 1ef archive puts ~370 MB of arm64 code in one __TEXT, past the
    # +/-128 MB reach of b/bl, so the link needs thunks.  Apple's ld-prime
    # refuses instead ("fixup error (kind=arm64_b26)", host-smoke 46439081510).
    # ld64.lld inserts them, but only within the budget set by --slop_scale.
    # The budget is not padding (LLVM 23.1.6: it is only the reserve compared
    # against the next input section's end in TextOutputSection::finalize).
    # 100 and 32768 both failed with "createThunk: FIXME: thunk range
    # overrun" (runs 46448289779, 46474528579) because slop*12 B was 393 KB
    # at most, while one input section here is 27,242,984 B: when the section
    # end advances by that much, pending call-site windows are already behind
    # it.  The reserve therefore has to exceed the largest input section:
    # 4,000,000 thunks * 12 B = 48 MB.  Measured: links and passes the smoke
    # test (run 46476201055).  Re-check on LLVM upgrades: upstream is replacing
    # fixed slop with a multipass island/thunk planner.
    find_program(WEBLOX_LD64_LLD NAMES ld64.lld)
    if(WEBLOX_LD64_LLD)
      target_link_options(weblox PRIVATE
        "-fuse-ld=${WEBLOX_LD64_LLD}" "-Wl,--slop_scale=4000000")
    else()
      message(WARNING
        "ld64.lld not found; falling back to -ld_classic. If the link fails "
        "with 'fixup error (kind=arm64_b26)', install lld.")
      target_link_options(weblox PRIVATE "-Wl,-ld_classic")
    endif()
  else()
    target_link_libraries(weblox PRIVATE
      "-Wl,--whole-archive" "${ENGINE_LIB}" "-Wl,--no-whole-archive")
  endif()
elseif(WIN32)
  target_link_options(weblox PRIVATE "-Wl,/STACK:8388608")
  # Only a shared Windows engine needs name-based constant lookup (WC.h does not
  # declare __declspec(dllimport)); static and source builds link them directly.
  target_compile_definitions(weblox PRIVATE WEBLOX_ENGINE_DLL=1)
  add_library(weblox_engine_lib SHARED IMPORTED)
  set_target_properties(weblox_engine_lib PROPERTIES
    IMPORTED_LOCATION "${ENGINE_SRC}/${ENGINE_SHARED}"
    IMPORTED_IMPLIB "${ENGINE_SRC}/${ENGINE_IMPLIB}")
  target_link_libraries(weblox PRIVATE weblox_engine_lib wc_runtime)
  add_custom_command(TARGET weblox POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
      "${ENGINE_SRC}/${ENGINE_SHARED}" "$<TARGET_FILE_DIR:weblox>/${ENGINE_SHARED}")
elseif(APPLE)
  # Apple's linker does not accept -l:filename.  The published dylib also has
  # an absolute install name, so rewrite a local copy to @rpath.
  set(ENGINE_RUNTIME "${CMAKE_CURRENT_BINARY_DIR}/${ENGINE_SHARED}")
  configure_file("${ENGINE_SRC}/${ENGINE_SHARED}" "${ENGINE_RUNTIME}" COPYONLY)
  find_program(INSTALL_NAME_TOOL install_name_tool REQUIRED)
  execute_process(
    COMMAND "${INSTALL_NAME_TOOL}" -id "@rpath/${ENGINE_SHARED}" "${ENGINE_RUNTIME}"
    RESULT_VARIABLE rc)
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "install_name_tool failed")
  endif()
  target_link_libraries(weblox PRIVATE "${ENGINE_RUNTIME}")
  set_target_properties(weblox PROPERTIES BUILD_RPATH "@loader_path")
else()
  # No SONAME in the published .so: link by bare name so DT_NEEDED is a plain
  # filename resolved through the rpath, not a cwd-relative path.
  target_link_directories(weblox PRIVATE "${ENGINE_SRC}")
  target_link_libraries(weblox PRIVATE "-l:${ENGINE_SHARED}")
  set_target_properties(weblox PROPERTIES BUILD_RPATH "$ORIGIN/engine")
endif()

enable_testing()
add_test(NAME smoke COMMAND weblox)
