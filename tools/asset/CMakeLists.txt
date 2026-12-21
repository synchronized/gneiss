# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Gneiss contributors

add_library(gneiss_asset_tools STATIC src/publish.cpp src/audio_import.cpp src/media_import.cpp src/cook.cpp src/writer.cpp src/identity.cpp src/journal.cpp src/document_store.cpp)
target_include_directories(gneiss_asset_tools PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(gneiss_asset_tools PUBLIC gneiss_scene_data gneiss_artifact PRIVATE gneiss_miniaudio)
gneiss_compile_options(gneiss_asset_tools)
# 工具实现变化自动使旧构建键失效。只记录内容摘要，不记录宿主路径。
set(implementation "${gneiss_core_identity}")
foreach(input IN ITEMS src/journal.cpp src/journal.h src/document_store.cpp src/document_store.h src/identity.cpp src/identity.h
                       src/audio_import.cpp ../../3rd/miniaudio/miniaudio.h ../../3rd/miniaudio/miniaudio.c
                       src/media_import.cpp src/media_import.h src/cook.cpp src/cook.h
                       src/writer.cpp src/writer.h src/pipeline.h
                       ../../engine/include/gneiss/resource/audio/clip.h
                       ../../engine/include/gneiss/resource/media/layout.h
                       ../../engine/include/gneiss/resource/physics/material.h
                       ../../engine/include/gneiss/infrastructure/asset/format.h
                       ../../engine/include/gneiss/infrastructure/asset/policy.h
                       ../../engine/src/resource/media/material.cpp
                       ../../engine/include/gneiss/resource/media/material.h
                       ../../engine/include/gneiss/resource/media/material_io.h
                       ../../engine/src/resource/media/media.cpp
                       ../../engine/include/gneiss/resource/media/media.h
                       ../../engine/src/resource/physics/material.cpp
                       ../../engine/include/gneiss/resource/physics/material_io.h
                       ../../engine/src/resource/scene/document.cpp
                       ../../engine/include/gneiss/resource/scene/document.h
                       ../../engine/src/resource/scene/graph_codec.h
                       ../../engine/src/resource/scene/migration.cpp
                       ../../engine/src/resource/scene/resolver.cpp
                       ../../engine/include/gneiss/resource/scene/resolver.h
                       ../../engine/include/gneiss/infrastructure/math/detail/pose.h
                       ../../engine/src/resource/scene/transforms.cpp
                       ../../engine/include/gneiss/resource/scene/graph.h
                       ../../engine/src/resource/scene/graph.cpp
                       ../../engine/src/resource/scene/scene_record.cpp
                       ../../engine/include/gneiss/resource/scene/scene_record.h)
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
