# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Gneiss contributors

# 与 Granit 示例共用固定归档，只向宿主导入器提供头文件。
caors_declare_dependency(stb DEFAULTS VERSION 2.30
  URL "https://codeload.github.com/nothings/stb/tar.gz/013ac3beddff3dbffafd5177e7972067cd2b5083"
  SHA256 b01aa93e1a968aed55f43e072c98ee401d2f20e897aabdb1a166c7166886ed11)
caors_cache_source(stb_src NAME stb VERSION_RANGE "2.30...<3" MARKER stb_image.h)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${stb_src}/stb_image.h")
file(SHA256 "${stb_src}/stb_image.h" stb_digest)

caors_declare_dependency(cgltf DEFAULTS VERSION 1.15
  URL "https://codeload.github.com/jkuhlmann/cgltf/tar.gz/360db1a95480fe102ae9c69b27c5d101167ff5ba"
  SHA256 445d135cf793232ae6a585ca1404e4ff28d4f4dbca070689034fe780370ac84a)
caors_cache_source(cgltf_src NAME cgltf VERSION_RANGE "1.15...<2" MARKER cgltf.h)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${cgltf_src}/cgltf.h")
file(SHA256 "${cgltf_src}/cgltf.h" cgltf_digest)

add_library(gneiss_asset_tools STATIC src/glb.cpp src/png.cpp src/publish.cpp src/audio_import.cpp src/media_import.cpp src/cook.cpp src/writer.cpp src/identity.cpp src/journal.cpp src/document_store.cpp)
target_include_directories(gneiss_asset_tools PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_include_directories(gneiss_asset_tools SYSTEM PRIVATE "${stb_src}" "${cgltf_src}")
target_link_libraries(gneiss_asset_tools PUBLIC gneiss_scene_data gneiss_artifact PRIVATE gneiss_miniaudio)
gneiss_compile_options(gneiss_asset_tools)
# 工具实现变化自动使旧构建键失效。只记录内容摘要，不记录宿主路径。
set(implementation "${gneiss_core_identity}${stb_digest}${cgltf_digest}")
foreach(input IN ITEMS src/journal.cpp src/journal.h src/document_store.cpp src/document_store.h src/identity.cpp src/identity.h
                       src/audio_import.cpp ../../3rd/miniaudio/miniaudio.h ../../3rd/miniaudio/miniaudio.c
                       src/glb.cpp src/png.cpp src/media_import.cpp src/media_import.h src/cook.cpp src/cook.h
                       src/writer.cpp src/writer.h src/pipeline.h
                       ../../engine/include/gneiss/resource/audio/clip.h
                       ../../engine/include/gneiss/resource/media/layout.h
                       ../../engine/include/gneiss/resource/physics/material.h
                       ../../engine/include/gneiss/infrastructure/asset/format.h
                       ../../engine/include/gneiss/infrastructure/asset/policy.h
                       ../../engine/src/resource/media/material.cpp
                       ../../engine/include/gneiss/resource/media/material.h
                       ../../engine/include/gneiss/resource/media/mesh_renderer_description.h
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
