# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Gneiss contributors

cmake_minimum_required(VERSION 3.23)
string(RANDOM LENGTH 24 nonce)
set(work "${CMAKE_CURRENT_BINARY_DIR}/prefab-${nonce}")
file(MAKE_DIRECTORY "${work}")
file(COPY_FILE "${CMAKE_CURRENT_LIST_DIR}/../../tools/asset/collection.glb" "${work}/collection.glb")
execute_process(COMMAND "${fixtures}" --check-collection "${work}/collection.glb"
  COMMAND_ERROR_IS_FATAL ANY)
set(source "${work}/tree.glb")
execute_process(COMMAND "${tool}" --pbr 4f2524f4-e7fa-4d0a-aa6d-8bbacd5803e9 --init-glb "${source}"
  COMMAND_ERROR_IS_FATAL ANY)
file(STRINGS "${source}.meta" row REGEX "^[+] glb[.]prefab[.]")
if(NOT row MATCHES "^[+] glb[.]prefab[.][^ ]+ ([0-9a-f-]+)$")
  message(FATAL_ERROR "缺少唯一的 Prefab 入口")
endif()
set(entry "${CMAKE_MATCH_1}")
execute_process(COMMAND "${tool}" --slang "${validator}" "${tint}" --split 16 1 1 msgpack
  "${work}/bundle" "${source}" "${sample}/textured.json" "${sample}/textured.slang"
  "${sample}/azure.ppm" COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${client}" --smoke "${work}/bundle" "${entry}"
  TIMEOUT 25 COMMAND_ERROR_IS_FATAL ANY OUTPUT_VARIABLE full_log)
if(NOT full_log MATCHES "surface_defaults=0[\r\n]")
  message(FATAL_ERROR "完整基色布局发生了额外分配 ${full_log}")
endif()

# 第二套坐标、逐槽变换和双面光照一起经过导入、打包与真实窗口绘制。
set(mapped "${work}/mapped.glb")
execute_process(COMMAND "${tool}" --pbr 4f2524f4-e7fa-4d0a-aa6d-8bbacd5803e9 --init-glb "${mapped}"
  COMMAND_ERROR_IS_FATAL ANY)
file(STRINGS "${mapped}.meta" mapped_row REGEX "^[+] glb[.]prefab[.]")
if(NOT mapped_row MATCHES "^[+] glb[.]prefab[.][^ ]+ ([0-9a-f-]+)$")
  message(FATAL_ERROR "缺少 UV1 预制体入口")
endif()
set(mapped_entry "${CMAKE_MATCH_1}")
execute_process(COMMAND "${tool}" --slang "${validator}" "${tint}" --split 16 1 1 msgpack
  "${work}/mapped" "${mapped}" "${sample}/textured.json" "${sample}/textured.slang"
  "${sample}/azure.ppm" COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${client}" --smoke "${work}/mapped" "${mapped_entry}"
  TIMEOUT 25 COMMAND_ERROR_IS_FATAL ANY)

# 同一设备上的两个材质仅声明基色与遮蔽。其余标准槽由 Granit 补齐。
file(READ "${sample}/textured.json" partial)
file(READ "${sample}/textured.slang" shader)
foreach(index IN ITEMS 3 4)
  string(JSON field GET "${partial}" "$value" "$value" parameters "$value" ${index})
  string(REPLACE "base_color_" "occlusion_" field "${field}")
  string(REPLACE "aa10" "aa16" field "${field}")
  string(REPLACE "aa11" "aa17" field "${field}")
  math(EXPR next "${index} + 2")
  string(JSON partial SET "${partial}" "$value" "$value" parameters "$value" ${next} "${field}")
endforeach()
string(REPLACE "[shader(\"fragment\")]" [=[
[[vk::binding(7,0)]] Texture2D<float4> occlusion_map;
[[vk::binding(8,0)]] SamplerState occlusion_sampler;
[shader("fragment")]]=] shader "${shader}")
string(REPLACE "tint.rgb *" "occlusion_map.Sample(occlusion_sampler, float2(0,0)).r * tint.rgb *"
  shader "${shader}")
file(WRITE "${work}/partial.json" "${partial}")
file(WRITE "${work}/partial.slang" "${shader}")
foreach(ext IN ITEMS json slang)
  file(COPY_FILE "${sample}/textured.${ext}.meta" "${work}/partial.${ext}.meta")
endforeach()
execute_process(COMMAND "${tool}" --slang "${validator}" "${tint}" --split 16 1 1 msgpack
  "${work}/partial" "${source}" "${work}/partial.json" "${work}/partial.slang"
  "${sample}/azure.ppm" COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${client}" --smoke "${work}/partial" "${entry}"
  TIMEOUT 20 COMMAND_ERROR_IS_FATAL ANY OUTPUT_VARIABLE partial_log)
if(NOT partial_log MATCHES "surface_defaults=1[\r\n]")
  message(FATAL_ERROR "两个材质没有复用同一组中性资源 ${partial_log}")
endif()

# 保留绑定名和类型，只把遮蔽采样器的身份改成自发光采样器。不可用默认值掩盖错误。
string(REPLACE "aa17" "aa19" mismatched "${partial}")
file(WRITE "${work}/partial.json" "${mismatched}")
execute_process(COMMAND "${tool}" --slang "${validator}" "${tint}" --split 16 1 1 msgpack
  "${work}/mismatch" "${source}" "${work}/partial.json" "${work}/partial.slang"
  "${sample}/azure.ppm" COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${client}" --smoke "${work}/mismatch" "${entry}"
  TIMEOUT 15 RESULT_VARIABLE code ERROR_VARIABLE detail ENCODING UTF-8)
if(NOT code STREQUAL "1" OR NOT detail MATCHES "准备材质绑定失败")
  message(FATAL_ERROR "未拒绝错误的采样器身份 ${code} ${detail}")
endif()

# 作者场景先于 GLB 输入。仅第一份实例覆盖子节点，重排改名后复用原文档。
execute_process(COMMAND "${fixtures}" --write-import-scene "${work}" COMMAND_ERROR_IS_FATAL ANY)
set(level "${work}/level.json")
set(nested "${work}/nested.json")
execute_process(COMMAND "${tool}" --init-scene "${nested}" COMMAND_ERROR_IS_FATAL ANY)
file(STRINGS "${nested}.meta" nested_row REGEX "^[+] scene_graph ")
string(REGEX REPLACE ".* " "" nested_id "${nested_row}")
file(STRINGS "${work}/derived.json.meta" derived_row REGEX "^[+] prefab ")
string(REGEX REPLACE ".* " "" derived_id "${derived_row}")
file(COPY_FILE "${work}/derived.json" "${work}/probe.json")
execute_process(COMMAND "${tool}" --init-prefab "${work}/probe.json" COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${tool}" --init-scene "${level}" COMMAND_ERROR_IS_FATAL ANY)
file(STRINGS "${level}.meta" row REGEX "^[+] scene_graph ")
string(REGEX REPLACE ".* " "" scene_id "${row}")
set(cook "${tool}" --slang "${validator}" "${tint}" --split 16 1 1 msgpack)
set(inputs "${level}" "${source}" "${sample}/textured.json" "${sample}/textured.slang"
  "${sample}/azure.ppm")
execute_process(COMMAND ${cook} "${work}/missing" "${level}" RESULT_VARIABLE status
  ERROR_VARIABLE detail ENCODING UTF-8)
if(NOT status STREQUAL "1" OR EXISTS "${work}/missing" OR NOT detail MATCHES "场景 ${scene_id}，来源 ${entry}")
  message(FATAL_ERROR "缺少模板时未拒绝构建 ${detail}")
endif()
foreach(pass IN ITEMS original renamed single replaced removed stable slot-conflict reversed migrated)
  if(pass STREQUAL "migrated")
    file(COPY_FILE "${work}/slot-conflict.glb" "${source}")
    string(REPLACE "slot.mesh.0.90000000-aaaa-4111-8111-111111111111 ?"
      "slot.mesh.0.90000000-aaaa-4111-8111-111111111111 80000000-aaaa-4111-8111-111111111111"
      mapping "${report}")
    file(WRITE "${work}/migrate.map" "${mapping}")
    execute_process(COMMAND "${tool}" --sync-glb "${source}" "${work}/migrate.map"
      COMMAND_ERROR_IS_FATAL ANY)
    file(SHA256 "${source}.meta" migrated_meta)
    execute_process(COMMAND "${tool}" --sync-glb "${source}" "${work}/migrate.map"
      RESULT_VARIABLE replay ERROR_QUIET)
    file(SHA256 "${source}.meta" replay_meta)
    if(NOT replay STREQUAL "1" OR NOT migrated_meta STREQUAL replay_meta)
      message(FATAL_ERROR "过期迁移清单被重复应用或改变身份文件")
    endif()
  elseif(NOT pass STREQUAL "original")
    file(COPY_FILE "${work}/${pass}.glb" "${source}")
    if(pass STREQUAL "slot-conflict")
      file(SHA256 "${source}.meta" before)
      file(STRINGS "${source}.meta" mesh REGEX "^[+] glb[.]mesh[.]11111111-")
      string(REGEX REPLACE ".* " "" mesh_id "${mesh}")
      set(conflict "mesh[.]0 网格 ${mesh_id} 缺少 90000000-aaaa-4111-8111-111111111111 新增 80000000-aaaa-4111-8111-111111111111")
      execute_process(COMMAND "${tool}" --inspect-glb "${source}" OUTPUT_VARIABLE report
        ENCODING UTF-8 COMMAND_ERROR_IS_FATAL ANY)
      execute_process(COMMAND "${tool}" --sync-glb "${source}" RESULT_VARIABLE status
        ERROR_VARIABLE detail ENCODING UTF-8)
      file(SHA256 "${source}.meta" after)
      if(NOT status STREQUAL "1" OR NOT before STREQUAL after OR
         NOT report MATCHES "# slot-conflict ${conflict}" OR NOT detail MATCHES "${conflict}")
        message(FATAL_ERROR "槽冲突未定位或错误写入了身份文件 ${detail} ${report}")
      endif()
    elseif(pass STREQUAL "stable")
      file(SHA256 "${source}.meta" before)
      execute_process(COMMAND "${tool}" --sync-glb "${source}" RESULT_VARIABLE status ERROR_QUIET)
      file(SHA256 "${source}.meta" after)
      if(NOT status STREQUAL "1" OR NOT before STREQUAL after)
        message(FATAL_ERROR "已有网格未确认就启用了槽身份")
      endif()
      execute_process(COMMAND "${tool}" --inspect-glb "${source}" OUTPUT_VARIABLE report
        COMMAND_ERROR_IS_FATAL ANY)
      string(REPLACE "slots.mesh.0 ?" "slots.mesh.0 accept" report "${report}")
      file(WRITE "${work}/slots.map" "${report}")
      execute_process(COMMAND "${tool}" --sync-glb "${source}" "${work}/slots.map"
        COMMAND_ERROR_IS_FATAL ANY)
    else()
      execute_process(COMMAND "${tool}" --sync-glb "${source}" COMMAND_ERROR_IS_FATAL ANY)
    endif()
  endif()
  # 逆依赖顺序传入场景、嵌套模板、Variant 和 GLB。替换组件时定位到派生文档。
  if(pass STREQUAL "original" OR pass STREQUAL "renamed" OR pass STREQUAL "replaced")
    set(target "${work}/nested-${pass}")
    execute_process(COMMAND ${cook} "${target}" "${nested}" "${work}/outer.json"
      "${work}/derived.json" "${source}" "${sample}/textured.json" "${sample}/textured.slang"
      "${sample}/azure.ppm" RESULT_VARIABLE status ERROR_VARIABLE detail ENCODING UTF-8)
    if(pass STREQUAL "replaced")
      if(NOT status STREQUAL "1" OR EXISTS "${target}" OR
         NOT detail MATCHES "来源 ${derived_id}.*路径/surface")
        message(FATAL_ERROR "派生覆盖冲突未定位 ${detail}")
      endif()
    elseif(status STREQUAL "0")
      execute_process(COMMAND "${fixtures}" --check-import-scene "${target}" "${nested_id}"
        "${entry}" nested COMMAND_ERROR_IS_FATAL ANY)
    else()
      message(FATAL_ERROR "嵌套模板打包失败 ${detail}")
    endif()
  endif()
  set(out "${work}/level-${pass}")
  execute_process(COMMAND ${cook} "${out}" ${inputs} RESULT_VARIABLE status ERROR_VARIABLE detail ENCODING UTF-8)
  if(pass STREQUAL "slot-conflict")
    if(NOT status STREQUAL "1" OR EXISTS "${out}" OR NOT detail MATCHES "${conflict}")
      message(FATAL_ERROR "打包未定位槽冲突或发布了无效产物 ${detail}")
    endif()
  elseif(pass STREQUAL "single")
    if(NOT status STREQUAL "1" OR EXISTS "${out}" OR NOT detail MATCHES "/additional_surfaces.*需要 1 个材质槽，实际 2")
      message(FATAL_ERROR "图元数量变化未拒绝旧材质槽覆盖 ${status} ${detail}")
    endif()
  elseif(pass STREQUAL "removed" OR pass STREQUAL "replaced")
    if(pass STREQUAL "replaced")
      set(path "/surface")
    else()
      set(path "/translation/x")
    endif()
    if(NOT status STREQUAL "1" OR EXISTS "${out}" OR
       NOT detail MATCHES "场景 ${scene_id}，条目 [0-9a-f-]+，模板 ${entry}，实例 ce35e20a-403d-4421-aa04-0183534c024a，对象 [0-9a-f-]+，组件 [0-9a-f-]+，路径${path}，缺少")
      message(FATAL_ERROR "失效覆盖未阻止发布 ${status} ${detail}")
    endif()
  elseif(status STREQUAL "0")
    execute_process(COMMAND "${fixtures}" --check-import-scene "${out}" "${scene_id}" "${entry}"
      COMMAND_ERROR_IS_FATAL ANY)
  else()
    message(FATAL_ERROR "场景构建失败 ${pass} ${detail}")
  endif()
endforeach()
