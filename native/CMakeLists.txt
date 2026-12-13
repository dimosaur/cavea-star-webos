# SPDX-License-Identifier: GPL-3.0-only
# Cavea Star, native. Targets: the Mac preview (PLATFORM=mac, default on macOS) and LG webOS (PLATFORM=webos,
# with -DCMAKE_TOOLCHAIN_FILE=webos.cmake).
cmake_minimum_required(VERSION 3.20)
project(cavea_native C CXX)

if(NOT PLATFORM)
  if(APPLE)
    set(PLATFORM mac)
  else()
    set(PLATFORM webos)
  endif()
endif()
set(APP_ID "io.github.dimosaur.caveastar" CACHE STRING "webOS app id")
set(APP_VERSION "" CACHE STRING "the version shown in Settings (package.json's when empty)")
if(NOT APP_VERSION AND EXISTS ${CMAKE_SOURCE_DIR}/../package.json)
  file(READ ${CMAKE_SOURCE_DIR}/../package.json PKG)
  string(JSON APP_VERSION GET "${PKG}" version)
endif()
set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()
set(TP ${CMAKE_SOURCE_DIR}/third_party)

# ---- third party: FreeType, HarfBuzz, FriBidi, cJSON, libwebp (decoder) ----
set(FT_MODULES base/ftbase base/ftinit base/ftsystem base/ftdebug base/ftbitmap base/ftglyph base/ftmm base/ftbbox
  base/ftsynth base/ftstroke gzip/ftgzip truetype/truetype sfnt/sfnt smooth/smooth autofit/autofit psnames/psnames
  pshinter/pshinter cff/cff psaux/psaux)
list(TRANSFORM FT_MODULES PREPEND ${TP}/freetype/src/)
list(TRANSFORM FT_MODULES APPEND .c)
file(GLOB FRIBIDI_SRC ${TP}/fribidi/lib/fribidi*.c)
file(GLOB WEBP_SRC ${TP}/webp/src/dec/*.c ${TP}/webp/src/dsp/*.c ${TP}/webp/src/utils/*.c)
add_library(tp STATIC ${FT_MODULES} ${TP}/harfbuzz/src/harfbuzz.cc ${FRIBIDI_SRC} ${TP}/cjson/cJSON.c
 ${WEBP_SRC})
target_include_directories(tp PUBLIC ${TP}/config ${TP}/freetype/include ${TP}/harfbuzz/src ${TP}/fribidi/lib
  ${TP}/config/fribidi ${TP}/cjson ${TP}/stb ${TP}/webp)
target_compile_definitions(tp PRIVATE FT2_BUILD_LIBRARY "FT_CONFIG_MODULES_H=<ftmodule-sb.h>" HAVE_FREETYPE=1
  HAVE_PTHREAD=1 WEBP_REDUCE_CSP)
set_source_files_properties(${FRIBIDI_SRC} PROPERTIES COMPILE_DEFINITIONS HAVE_CONFIG_H)
target_compile_options(tp PRIVATE -w $<$<COMPILE_LANGUAGE:CXX>:-fno-exceptions -fno-rtti>)

# ---- the app ----
file(GLOB APP_SRC src/*.c src/core/*.c src/ui/*.c src/screens/*.c src/platform/${PLATFORM}/*.c)
if(PLATFORM STREQUAL "webos")
  list(APPEND APP_SRC src/video/video_webos.cc src/video/isa_host.cc src/video/starfish_player.cc)
else()
  list(APPEND APP_SRC src/video/video_mac.c)
endif()
add_executable(cavea-native ${APP_SRC})
target_include_directories(cavea-native PRIVATE src third_party/kodi-dev-kit/include)
target_compile_definitions(cavea-native PRIVATE _GNU_SOURCE "SB_APP_ID=\"${APP_ID}\"" "CAVEA_VERSION=\"${APP_VERSION}\"")
target_compile_options(cavea-native PRIVATE -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers
  $<$<COMPILE_LANGUAGE:C>:-fno-strict-aliasing>)
target_link_libraries(cavea-native PRIVATE tp)

if(PLATFORM STREQUAL "webos")
  target_compile_definitions(cavea-native PRIVATE SB_WEBOS=1 _FILE_OFFSET_BITS=64)
  target_link_libraries(cavea-native PRIVATE SDL2 GLESv2 curl z playerAPIs pf-1.0 dl pthread m)
  target_link_options(cavea-native PRIVATE -static-libstdc++ -static-libgcc -Wl,--gc-sections)

else()
  find_package(PkgConfig REQUIRED)
  pkg_check_modules(SDL2 REQUIRED sdl2)
  find_package(CURL REQUIRED)
  target_compile_definitions(cavea-native PRIVATE SB_MAC=1 GL_SILENCE_DEPRECATION "CAVEA_ASSETS=\"${CMAKE_SOURCE_DIR}/assets\"")
  target_include_directories(cavea-native PRIVATE ${SDL2_INCLUDE_DIRS})
  target_link_directories(cavea-native PRIVATE ${SDL2_LIBRARY_DIRS})
  target_link_libraries(cavea-native PRIVATE ${SDL2_LIBRARIES} CURL::libcurl z "-framework OpenGL")
endif()
