# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Gneiss contributors

set(miniaudio_dir "${CMAKE_CURRENT_LIST_DIR}/../../3rd/miniaudio")
if(NOT EXISTS "${miniaudio_dir}/miniaudio.h")
  message(FATAL_ERROR "构建资产工具或离线音频需要 git submodule update --init 3rd/miniaudio")
endif()
add_library(gneiss_miniaudio STATIC "${miniaudio_dir}/miniaudio.c")
set_source_files_properties("${miniaudio_dir}/miniaudio.c" PROPERTIES LANGUAGE CXX)
target_include_directories(gneiss_miniaudio SYSTEM PUBLIC "$<BUILD_INTERFACE:${miniaudio_dir}>")
target_compile_definitions(gneiss_miniaudio PUBLIC MA_NO_ENGINE MA_NO_NODE_GRAPH
    MA_NO_RESOURCE_MANAGER MA_NO_GENERATION MA_NO_ENCODING MA_NO_FLAC MA_NO_MP3)
if(GNEISS_AUDIO_DEVICE)
  find_package(Threads REQUIRED)
  target_link_libraries(gneiss_miniaudio PRIVATE Threads::Threads ${CMAKE_DL_LIBS})
else()
  target_compile_definitions(gneiss_miniaudio PUBLIC MA_NO_DEVICE_IO MA_NO_THREADING)
endif()
