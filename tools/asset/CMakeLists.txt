# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Gneiss contributors

set(miniaudio_dir "${CMAKE_CURRENT_SOURCE_DIR}/../../3rd/miniaudio")
if(NOT EXISTS "${miniaudio_dir}/miniaudio.h")
  message(FATAL_ERROR "构建资产工具需要 git submodule update --init 3rd/miniaudio")
endif()
add_library(gneiss_wav_decoder STATIC "${miniaudio_dir}/miniaudio.c")
set_source_files_properties("${miniaudio_dir}/miniaudio.c" PROPERTIES LANGUAGE CXX)
target_include_directories(gneiss_wav_decoder SYSTEM PUBLIC "${miniaudio_dir}")
target_compile_definitions(gneiss_wav_decoder PUBLIC MA_NO_DEVICE_IO MA_NO_ENGINE MA_NO_NODE_GRAPH
    MA_NO_RESOURCE_MANAGER MA_NO_THREADING MA_NO_GENERATION MA_NO_ENCODING MA_NO_FLAC MA_NO_MP3)

add_library(gneiss_asset_tools STATIC src/audio_import.cpp src/media_import.cpp src/cook.cpp src/writer.cpp src/identity.cpp)
target_include_directories(gneiss_asset_tools PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(gneiss_asset_tools PUBLIC gneiss_scene_data gneiss_artifact PRIVATE gneiss_wav_decoder)
gneiss_compile_options(gneiss_asset_tools)
# 工具实现变化自动使旧构建键失效。只记录内容摘要，不记录宿主路径。
set(implementation "${gneiss_caors_commit}")
foreach(input IN ITEMS src/audio_import.cpp ../../3rd/miniaudio/miniaudio.h ../../3rd/miniaudio/miniaudio.c
                       src/media_import.cpp src/media_import.hpp src/cook.cpp src/cook.hpp
                       src/writer.cpp src/writer.hpp src/pipeline.hpp
                       ../../engine/src/resource/media.cpp
                       ../../engine/src/resource/media.hpp
                       ../../engine/src/resource/physics/material.cpp
                       ../../engine/src/resource/physics/material.hpp
                       ../../engine/src/resource/scene/scene_record.cpp
                       ../../engine/src/resource/scene/scene_record.hpp)
  set(path "${CMAKE_CURRENT_SOURCE_DIR}/${input}")
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${path}")
  file(SHA256 "${path}" digest)
  string(APPEND implementation "${digest}")
endforeach()
string(SHA256 signature "${implementation}")
target_compile_definitions(gneiss_asset_tools PRIVATE GNEISS_TOOL_FINGERPRINT="${signature}")

if(TARGET gneiss_miniz)
  target_link_libraries(gneiss_asset_tools PRIVATE gneiss_miniz)
endif()
