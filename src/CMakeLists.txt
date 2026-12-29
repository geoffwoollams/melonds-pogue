# melonds-pogue: the program in this folder around melonDS's core (MELONDS) and pogue-overlay (POGUE_OVERLAY).
# scripts/build.sh gives the folders.
cmake_minimum_required(VERSION 3.22)
project(melonds-pogue C CXX ASM)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_INTERPROCEDURAL_OPTIMIZATION ${LTO})
set(CMAKE_POLICY_DEFAULT_CMP0069 NEW)
set(CMAKE_POLICY_DEFAULT_CMP0077 NEW)
set(THREADS_PREFER_PTHREAD_FLAG ON)
find_package(Threads REQUIRED)
find_package(SDL3 REQUIRED CONFIG)
add_compile_options(-ffunction-sections -fdata-sections)

include(core.cmake)

# ---- .zip and .7z, and what states are compressed with
file(WRITE ${CMAKE_BINARY_DIR}/miniz/miniz_export.h "#define MINIZ_EXPORT\n")
add_library(miniz STATIC ${MINIZ}/miniz.c ${MINIZ}/miniz_tdef.c ${MINIZ}/miniz_tinfl.c ${MINIZ}/miniz_zip.c)
target_include_directories(miniz PUBLIC ${MINIZ} ${CMAKE_BINARY_DIR}/miniz)
set(z ${SEVENZIP}/C)
add_library(7zip STATIC ${z}/7zAlloc.c ${z}/7zArcIn.c ${z}/7zBuf.c ${z}/7zBuf2.c ${z}/7zCrc.c ${z}/7zCrcOpt.c ${z}/7zDec.c ${z}/7zStream.c
  ${z}/Bcj2.c ${z}/Bra.c ${z}/Bra86.c ${z}/BraIA64.c ${z}/CpuArch.c ${z}/Delta.c ${z}/Lzma2Dec.c ${z}/LzmaDec.c ${z}/Ppmd7.c ${z}/Ppmd7Dec.c)
target_include_directories(7zip PUBLIC ${z})
target_compile_definitions(7zip PRIVATE Z7_PPMD_SUPPORT)

# ---- the menu and the title bar
set(POGUE_OVERLAY_DEMO OFF)
add_subdirectory(${POGUE_OVERLAY} pogue-overlay)

# ---- the program
add_executable(melonds-pogue main.cpp archive.cpp audio.cpp console.cpp game.cpp graphics.cpp input.cpp microphone.cpp names.c net.cpp peers.c
  platform.cpp roms.cpp save.cpp screens.cpp script.cpp settings.cpp states.cpp texts.cpp video.cpp watch.cpp wireless.cpp
  ${POGUE_OVERLAY}/examples/pogue_overlay_gl.c)
set_property(SOURCE peers.c names.c PROPERTY COMPILE_DEFINITIONS _GNU_SOURCE)
set_property(SOURCE names.c APPEND PROPERTY COMPILE_DEFINITIONS "NAMES_LIST=\"${CMAKE_CURRENT_LIST_DIR}/player_names.txt\"")
set_property(SOURCE names.c APPEND PROPERTY OBJECT_DEPENDS ${CMAKE_CURRENT_LIST_DIR}/player_names.txt)
target_compile_definitions(melonds-pogue PRIVATE MELONDS_POGUE_VERSION="${MELONDS_POGUE_VERSION}")
target_compile_options(melonds-pogue PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-Wall -Wextra -Wno-unused-parameter -Wno-unused-function>)
target_include_directories(melonds-pogue PRIVATE ${POGUE_OVERLAY}/examples)
target_link_libraries(melonds-pogue PRIVATE core miniz 7zip pogue-overlay-sdl3 pogue-update SDL3::SDL3 Threads::Threads)
target_link_options(melonds-pogue PRIVATE -static-libstdc++ -static-libgcc -Wl,--gc-sections -Wl,-z,relro,-z,now)
