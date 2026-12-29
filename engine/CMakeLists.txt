# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Gneiss contributors

include(GNUInstallDirs)
option(GNEISS_NATIVE_IO "启用 libuv 可信目录异步区间读取" OFF)
foreach(feature IN ITEMS NATIVE_IO OFFLINE_AUDIO AUDIO_DEVICE)
  set(GNEISS_HAS_${feature} "${GNEISS_${feature}}")
endforeach()
configure_file(config.h.in include/gneiss/config.h @ONLY)

add_library(gneiss_headers INTERFACE)
add_library(gneiss::headers ALIAS gneiss_headers)
target_include_directories(gneiss_headers INTERFACE
  "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>"
  "$<BUILD_INTERFACE:${CMAKE_CURRENT_BINARY_DIR}/include>"
  "$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>")
target_compile_features(gneiss_headers INTERFACE cxx_std_20)
add_library(gneiss_foundation INTERFACE)
target_link_libraries(gneiss_foundation INTERFACE gneiss_headers "$<BUILD_INTERFACE:caors::caors>")

if(GNEISS_ANIMATION)
  add_library(gneiss_animation STATIC src/function/animation/sampling.cpp)
  target_include_directories(gneiss_animation PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src/function/animation")
  target_link_libraries(gneiss_animation PUBLIC ozz_runtime gneiss_foundation)
  gneiss_compile_options(gneiss_animation)
endif()

add_library(gneiss_scene_data STATIC
  src/resource/scene/scene_record.cpp
  src/resource/scene/graph.cpp
  src/resource/scene/resolver.cpp
  src/resource/scene/document.cpp
  src/resource/scene/migration.cpp
  src/resource/scene/override_edit.cpp
  src/resource/scene/instance_edit.cpp
  src/resource/scene/transforms.cpp
  src/resource/physics/material.cpp
  src/resource/media/material.cpp
  src/resource/media/media.cpp)
target_link_libraries(gneiss_scene_data PUBLIC gneiss_foundation PRIVATE caors::math_serialization)
gneiss_compile_options(gneiss_scene_data)

add_library(gneiss_io STATIC src/infrastructure/io/file.cpp src/infrastructure/io/http.cpp)
add_library(gneiss_vfs STATIC src/infrastructure/vfs/vfs.cpp src/infrastructure/vfs/http.cpp src/infrastructure/vfs/package.cpp)
target_link_libraries(gneiss_io PUBLIC gneiss_foundation)
gneiss_compile_options(gneiss_io)
target_link_libraries(gneiss_vfs PUBLIC gneiss_io)
gneiss_compile_options(gneiss_vfs)

add_library(gneiss_artifact STATIC src/infrastructure/asset/artifact.cpp)
target_link_libraries(gneiss_artifact PUBLIC gneiss_vfs)
gneiss_compile_options(gneiss_artifact)
option(GNEISS_DEFLATE "使用仓库固定的 miniz 读写独立压缩块" OFF)
if(GNEISS_DEFLATE)
  enable_language(C)
  set(miniz_root "${CMAKE_CURRENT_SOURCE_DIR}/../3rd/miniz")
  if(NOT EXISTS "${miniz_root}/miniz.c")
    message(FATAL_ERROR "启用 GNEISS_DEFLATE 前请初始化 3rd/miniz 子模块")
  endif()
  file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/miniz_export.h" "#pragma once\n#define MINIZ_EXPORT\n")
  add_library(gneiss_miniz STATIC "${miniz_root}/miniz.c" "${miniz_root}/miniz_tinfl.c")
  if(GNEISS_BUILD_ASSET_TOOLS AND NOT CMAKE_CROSSCOMPILING)
    target_sources(gneiss_miniz PRIVATE "${miniz_root}/miniz_tdef.c")
  endif()
  target_include_directories(gneiss_miniz SYSTEM PUBLIC "$<BUILD_INTERFACE:${miniz_root}>" "$<BUILD_INTERFACE:${CMAKE_CURRENT_BINARY_DIR}>")
  target_compile_definitions(gneiss_miniz PUBLIC MINIZ_NO_ZLIB_APIS MINIZ_NO_ZLIB_COMPATIBLE_NAMES
    MINIZ_NO_STDIO MINIZ_NO_TIME MINIZ_NO_ARCHIVE_APIS)
  target_compile_definitions(gneiss_miniz INTERFACE GNEISS_DEFLATE)
  target_link_libraries(gneiss_artifact PRIVATE gneiss_miniz)
endif()

add_library(gneiss_assets STATIC
  src/infrastructure/asset/chunks.cpp
  src/infrastructure/asset/index.cpp
  src/infrastructure/asset/manager.cpp
)
target_link_libraries(gneiss_assets PUBLIC gneiss_artifact)
gneiss_compile_options(gneiss_assets)
set(entt_root "${CMAKE_CURRENT_SOURCE_DIR}/../3rd/entt/src")
if(NOT EXISTS "${entt_root}/entt/entity/registry.hpp")
  message(FATAL_ERROR "构建 World 需要 git submodule update --init 3rd/entt")
endif()
add_library(gneiss_world STATIC
  src/function/world/world.cpp
  src/function/ecs/storage.cpp
  src/function/ecs/scheduler.cpp
  src/function/transform/hierarchy.cpp)
target_include_directories(gneiss_world SYSTEM PUBLIC
  "$<BUILD_INTERFACE:${entt_root}>"
  "$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}/gneiss-deps>")
target_link_libraries(gneiss_world PUBLIC gneiss_foundation caors::math)
gneiss_compile_options(gneiss_world)
add_library(gneiss_scene_runtime STATIC
  src/function/scene/scene_instance.cpp
  src/function/scene/scene_components.cpp)
target_link_libraries(gneiss_scene_runtime PUBLIC gneiss_assets gneiss_scene_data gneiss_world caors::math_serialization)
gneiss_compile_options(gneiss_scene_runtime)

add_library(gneiss_application STATIC src/application/application.cpp)
if(NOT gneiss_backend STREQUAL "NONE")
  target_sources(gneiss_application PRIVATE src/application/render_extract.cpp)
  target_include_directories(gneiss_application PRIVATE src/function/rendering)
endif()
foreach(domain IN ITEMS application world assets io)
  target_link_libraries(gneiss_${domain} PRIVATE caors::profiling)
endforeach()
target_link_libraries(gneiss_application PUBLIC gneiss_scene_runtime)
gneiss_compile_options(gneiss_application)
if(GNEISS_OFFLINE_AUDIO)
  add_library(gneiss_audio STATIC
    src/function/audio/audio_context.cpp
    src/function/audio/mixer.cpp
    src/function/audio/device.cpp)
  target_link_libraries(gneiss_audio PUBLIC gneiss_assets gneiss_scene_data gneiss_world PRIVATE gneiss_miniaudio)
  gneiss_compile_options(gneiss_audio)
  target_link_libraries(gneiss_application PUBLIC gneiss_audio)
endif()

if(GNEISS_NATIVE_IO)
  include("${CMAKE_CURRENT_SOURCE_DIR}/../cmake/dependencies/libuv.cmake")
  gneiss_native_io()
  target_sources(gneiss_vfs PRIVATE src/infrastructure/vfs/directory.cpp)
endif()

if(gneiss_target_SYSTEM STREQUAL "Emscripten")
  target_sources(gneiss_io PRIVATE src/infrastructure/io/browser.cpp)
  # Emscripten 默认允许 throw 却移除捕获路径。协程生产者与系统回调需要交付失败并排空。
  target_compile_options(gneiss_foundation INTERFACE "$<$<COMPILE_LANGUAGE:CXX>:-fexceptions>")
  target_link_options(gneiss_foundation INTERFACE -fexceptions)
endif()

# 默认宿主组合。领域测试与工具继续只链接实际使用的目标。
add_library(gneiss_engine INTERFACE)
add_library(gneiss::engine ALIAS gneiss_engine)
target_link_libraries(gneiss_engine INTERFACE gneiss_application)

set(gneiss_domains headers foundation io vfs artifact assets scene_data world scene_runtime application engine)
if(TARGET gneiss_audio)
  list(APPEND gneiss_domains audio)
endif()
foreach(domain IN LISTS gneiss_domains)
  set_target_properties(gneiss_${domain} PROPERTIES EXPORT_NAME "${domain}")
  if(NOT TARGET gneiss::${domain})
    add_library(gneiss::${domain} ALIAS gneiss_${domain})
  endif()
endforeach()
option(GNEISS_INSTALL "安装原生 C++ 头、库与 CMake 包" ${PROJECT_IS_TOP_LEVEL})
if(GNEISS_INSTALL)
  include("${CMAKE_CURRENT_SOURCE_DIR}/../cmake/install.cmake")
endif()
