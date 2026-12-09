# Settings for the non-Windows port (macOS arm64 first, iOS later).
#
# - Code/Platform/compat/rebel_compat.h is force-included in every translation unit and
#   provides the MSVC keywords, CRT functions and Win32 types the code base expects.
# - Code/Platform/win32shim holds minimal stand-ins for <windows.h> and friends so the
#   existing #include lines keep working while the platform layer is replaced.

set(REBEL_PORT ON)
enable_testing()
set(REBEL_PLATFORM_DIR ${CMAKE_SOURCE_DIR}/Code/Platform)

# DXVK (Direct3D 9 -> Vulkan; MoltenVK -> Metal on Apple). Same fork and commit GeneralsX
# ships on macOS. Its native headers also provide the Win32 base types and COM plumbing.
# Set REBEL_DXVK_SOURCE_DIR to use an existing checkout (with the directx submodule).
include(FetchContent)
set(REBEL_DXVK_REPOSITORY https://github.com/generalsx-project/dxvk.git)
set(REBEL_DXVK_REF f66da559fd48cd55ddfebca38ed0f708c0f76a24)
set(REBEL_DXVK_SOURCE_DIR "" CACHE PATH "Existing DXVK checkout (empty: download)")
if(NOT REBEL_DXVK_SOURCE_DIR)
    FetchContent_Declare(rebel_dxvk
        GIT_REPOSITORY ${REBEL_DXVK_REPOSITORY}
        GIT_TAG ${REBEL_DXVK_REF}
        GIT_SUBMODULES include/native/directx
        GIT_SHALLOW FALSE
    )
    FetchContent_MakeAvailable(rebel_dxvk)
    set(REBEL_DXVK_SOURCE_DIR ${rebel_dxvk_SOURCE_DIR})
endif()
if(NOT EXISTS ${REBEL_DXVK_SOURCE_DIR}/include/native/directx/d3d9.h)
    message(FATAL_ERROR "DXVK headers not found in ${REBEL_DXVK_SOURCE_DIR} (missing directx submodule?)")
endif()

# Order matters: our windows.h shim first, then DXVK's Win32 and DirectX headers.
include_directories(SYSTEM ${REBEL_PLATFORM_DIR}/win32shim)
include_directories(SYSTEM ${REBEL_DXVK_SOURCE_DIR}/include/native/windows)
include_directories(SYSTEM ${REBEL_DXVK_SOURCE_DIR}/include/native/directx)
include_directories(${REBEL_PLATFORM_DIR}/compat)

# REBEL_NO_WOL: Westwood Online (COM-based, servers shut down in 2013) is left out.
add_compile_definitions(REBEL_PORT=1 _UNIX=1 REBEL_NO_WOL=1)

add_compile_options(
    "SHELL:-include ${REBEL_PLATFORM_DIR}/compat/rebel_compat.h"
    -fno-strict-aliasing
    -fsigned-char            # MSVC char is signed; arm64 default is unsigned
    -Wno-everything          # phase 0: silence legacy warnings, re-enable selectively later
    -Wint-to-pointer-cast    # ...but keep the ones that matter for 64-bit
    -Wpointer-to-int-cast
    -Wshorten-64-to-32
    # MSVC accepts class objects (safe_float and friends) in "..." arguments; clang compiles
    # them into a trap that aborts at run time. Make each one a build error instead.
    -Werror=non-pod-varargs
    # Asserts and logs name source files; keep the builder's folders out of the binaries.
    "-ffile-prefix-map=${CMAKE_SOURCE_DIR}/="
)

# Case-sensitive file systems (iOS, Linux) need exact header names; macOS is case-insensitive
# by default, so this is not enforced yet.

# Windows system libraries named in target_link_libraries() all over the tree. Empty
# INTERFACE targets with the same names turn them into no-ops instead of -l flags.
foreach(winlib winmm ws2_32 dinput8 version vfw32 Vfw32 imagehlp shlwapi odbc32 odbccp32)
    if(NOT TARGET ${winlib})
        add_library(${winlib} INTERFACE)
    endif()
endforeach()

# Stand-ins for the Windows SDK packages found in the top-level CMakeLists on Windows.
# Direct3D/D3DX headers come later from the renderer backend; Miles and Bink are replaced.
# D3DX: the few helpers the engine uses, on top of the d3d9 interfaces (Platform/d3dx).
add_library(RebelD3DX STATIC ${REBEL_PLATFORM_DIR}/d3dx/d3dx9_port.cpp)
add_library(Microsoft::D3DX9 ALIAS RebelD3DX)
# Miles Sound System replacement (Platform/miles): same API, our implementation.
include_directories(${REBEL_PLATFORM_DIR}/miles)
# REBEL_AUDIO_BACKEND: sdl (SDL3 output and mixer, AudioToolbox decoders on Apple) or null (silent).
set(REBEL_AUDIO_BACKEND "sdl" CACHE STRING "Miles replacement backend: sdl or null")
if(REBEL_AUDIO_BACKEND STREQUAL "sdl")
    find_package(SDL3 REQUIRED CONFIG)
    add_library(RebelMiles STATIC ${REBEL_PLATFORM_DIR}/miles/mss_sdl.cpp)
    target_link_libraries(RebelMiles PUBLIC SDL3::SDL3)
    if(APPLE)
        target_link_libraries(RebelMiles PUBLIC "-framework AudioToolbox" "-framework CoreFoundation")
    endif()
else()
    add_library(RebelMiles STATIC ${REBEL_PLATFORM_DIR}/miles/mss_null.cpp)
endif()
set(MSS_LIBRARIES RebelMiles)
set(MSS_INCLUDE_DIRS ${REBEL_PLATFORM_DIR}/miles)
set(BINK_LIBRARIES "")

# Win32 subset implemented on POSIX. Linked into every target created after this point.
add_library(RebelPlatform STATIC ${REBEL_PLATFORM_DIR}/win32shim.cpp ${REBEL_PLATFORM_DIR}/win32shim_sync.cpp
    ${REBEL_PLATFORM_DIR}/win32shim_user.cpp ${REBEL_PLATFORM_DIR}/win32shim_gdi.cpp
    ${REBEL_PLATFORM_DIR}/win32shim_misc.cpp)
if(APPLE)
    target_link_libraries(RebelPlatform PUBLIC "-framework CoreText" "-framework CoreGraphics" "-framework CoreFoundation")
endif()
link_libraries(RebelPlatform)

# Bring-up smoke test (see Code/Platform/tests). Added from Code/CMakeLists.txt once the
# core libraries exist.
function(rebel_port_add_smoke_test)
    add_executable(port_smoke ${REBEL_PLATFORM_DIR}/tests/port_smoke.cpp)
    target_link_libraries(port_smoke PRIVATE WWSaveLoad WWBitPack WWUtil WWMath WWLib WWDebug)
    enable_testing()
    add_test(NAME port_smoke COMMAND port_smoke)

    add_executable(rebel_mixinfo ${REBEL_PLATFORM_DIR}/tools/mixinfo.cpp)
    target_link_libraries(rebel_mixinfo PRIVATE WWLib WWDebug)
endfunction()
