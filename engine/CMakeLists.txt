# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Gneiss contributors

# 仅为同源码宿主提供内部接口，不安装或导出。
add_library(gneiss_foundation INTERFACE)
target_include_directories(gneiss_foundation INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_compile_features(gneiss_foundation INTERFACE cxx_std_20)
target_link_libraries(gneiss_foundation INTERFACE caors::caors)

add_library(gneiss_scene_data STATIC src/function/scene/scene_record.cpp)
target_link_libraries(gneiss_scene_data PUBLIC gneiss_foundation)
target_compile_options(gneiss_scene_data PRIVATE "$<$<CXX_COMPILER_ID:MSVC>:/utf-8;/W4;/WX>")

add_library(gneiss_application STATIC src/function/application/application.cpp)
target_link_libraries(gneiss_application PUBLIC gneiss_scene_data)
target_compile_options(gneiss_application PRIVATE "$<$<CXX_COMPILER_ID:MSVC>:/utf-8;/W4;/WX>")

add_library(gneiss_io STATIC src/function/io/file.cpp src/function/io/vfs.cpp src/function/io/http.cpp)
target_link_libraries(gneiss_io PUBLIC gneiss_foundation)
target_compile_options(gneiss_io PRIVATE "$<$<CXX_COMPILER_ID:MSVC>:/utf-8;/W4;/WX>")
target_link_libraries(gneiss_application PUBLIC gneiss_io)

option(GNEISS_NATIVE_IO "启用 libuv 可信目录只读快照" OFF)
if(GNEISS_NATIVE_IO)
  include("${CMAKE_CURRENT_SOURCE_DIR}/../cmake/dependencies/libuv.cmake")
  gneiss_native_io()
endif()

if(EMSCRIPTEN)
  target_sources(gneiss_io PRIVATE src/function/io/browser.cpp)
endif()
