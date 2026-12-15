# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Gneiss contributors

# 仅为同源码宿主提供内部接口，不安装或导出。
add_library(gneiss_foundation INTERFACE)
target_include_directories(gneiss_foundation INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_compile_features(gneiss_foundation INTERFACE cxx_std_20)
target_link_libraries(gneiss_foundation INTERFACE caors::caors)

add_library(gneiss_scene_data STATIC src/resource/scene/scene_record.cpp)
target_link_libraries(gneiss_scene_data PUBLIC gneiss_foundation)
gneiss_compile_options(gneiss_scene_data)

add_library(gneiss_io STATIC src/infrastructure/io/file.cpp src/infrastructure/io/http.cpp)
add_library(gneiss_vfs STATIC src/infrastructure/vfs/vfs.cpp src/infrastructure/vfs/http.cpp src/infrastructure/vfs/package.cpp)
target_link_libraries(gneiss_io PUBLIC gneiss_foundation)
gneiss_compile_options(gneiss_io)
target_link_libraries(gneiss_vfs PUBLIC gneiss_io)
gneiss_compile_options(gneiss_vfs)

add_library(gneiss_artifact STATIC src/resource/asset/artifact.cpp)
target_link_libraries(gneiss_artifact PUBLIC gneiss_vfs)
gneiss_compile_options(gneiss_artifact)

add_library(gneiss_assets STATIC
  src/resource/asset/chunks.cpp
  src/resource/asset/manager.cpp
)
target_link_libraries(gneiss_assets PUBLIC gneiss_artifact)
gneiss_compile_options(gneiss_assets)
add_library(gneiss_application STATIC src/application/application.cpp)
target_link_libraries(gneiss_application PUBLIC gneiss_assets gneiss_scene_data)
gneiss_compile_options(gneiss_application)

option(GNEISS_NATIVE_IO "启用 libuv 可信目录异步区间读取" OFF)
if(GNEISS_NATIVE_IO)
  include("${CMAKE_CURRENT_SOURCE_DIR}/../cmake/dependencies/libuv.cmake")
  gneiss_native_io()
  target_sources(gneiss_vfs PRIVATE src/infrastructure/vfs/directory.cpp)
endif()

if(gneiss_target_SYSTEM STREQUAL "Emscripten")
  target_sources(gneiss_io PRIVATE src/infrastructure/io/browser.cpp)
endif()
