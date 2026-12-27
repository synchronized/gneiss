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
  TIMEOUT 25 COMMAND_ERROR_IS_FATAL ANY)

# 作者场景先于 GLB 输入。仅第一份实例覆盖子节点，重排改名后复用原文档。
execute_process(COMMAND "${fixtures}" --write-import-scene "${work}" COMMAND_ERROR_IS_FATAL ANY)
set(level "${work}/level.json")
execute_process(COMMAND "${tool}" --init-scene "${level}" COMMAND_ERROR_IS_FATAL ANY)
file(STRINGS "${level}.meta" row REGEX "^[+] scene_graph ")
string(REGEX REPLACE ".* " "" scene_id "${row}")
set(cook "${tool}" --slang "${validator}" "${tint}" --split 16 1 1 msgpack)
set(inputs "${level}" "${source}" "${sample}/textured.json" "${sample}/textured.slang"
  "${sample}/azure.ppm")
execute_process(COMMAND ${cook} "${work}/missing" "${level}" RESULT_VARIABLE status
  ERROR_VARIABLE detail ENCODING UTF-8)
if(NOT status STREQUAL "1" OR EXISTS "${work}/missing" OR NOT detail MATCHES "场景展开失败")
  message(FATAL_ERROR "缺少模板时未拒绝构建 ${detail}")
endif()
foreach(pass IN ITEMS original renamed removed)
  if(NOT pass STREQUAL "original")
    file(COPY_FILE "${work}/${pass}.glb" "${source}")
    execute_process(COMMAND "${tool}" --sync-glb "${source}" COMMAND_ERROR_IS_FATAL ANY)
  endif()
  set(out "${work}/level-${pass}")
  execute_process(COMMAND ${cook} "${out}" ${inputs} RESULT_VARIABLE status ERROR_VARIABLE detail ENCODING UTF-8)
  if(pass STREQUAL "removed")
    if(NOT status STREQUAL "1" OR EXISTS "${out}" OR NOT detail MATCHES "场景展开失败")
      message(FATAL_ERROR "失效覆盖未阻止发布 ${status} ${detail}")
    endif()
  elseif(status STREQUAL "0")
    execute_process(COMMAND "${fixtures}" --check-import-scene "${out}" "${scene_id}" "${entry}"
      COMMAND_ERROR_IS_FATAL ANY)
  else()
    message(FATAL_ERROR "场景构建失败 ${pass} ${detail}")
  endif()
endforeach()
