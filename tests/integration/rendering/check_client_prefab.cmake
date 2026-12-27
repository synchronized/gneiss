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
