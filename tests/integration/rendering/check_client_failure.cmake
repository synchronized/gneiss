# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Gneiss contributors

cmake_minimum_required(VERSION 3.23)
set(broken "${CMAKE_CURRENT_BINARY_DIR}/invalid-scene")
file(MAKE_DIRECTORY "${broken}")
foreach(name IN ITEMS manifest.txt part-0.gnpk)
  file(COPY_FILE "${scene}/${name}" "${broken}/${name}")
endforeach()
file(WRITE "${broken}/assets.gnms" "truncated")
execute_process(COMMAND "${client}" "${broken}" 6a45e7c2-648e-45a2-aef7-d3e22a3b84d9
  TIMEOUT 20 RESULT_VARIABLE code ERROR_VARIABLE detail ENCODING UTF-8)
if(NOT code STREQUAL "1" OR NOT detail MATCHES "场景分包校验失败")
  message(FATAL_ERROR "损坏清单未按预期退出 (${code}) ${detail}")
endif()

# 移除方向光并重新打包，保证清单和包本身一致，检查场景语义错误。
file(READ "${sample}/scene.json" original)
string(JSON missing REMOVE "${original}" "$value" "$value" objects "$value" 1)
file(WRITE "${broken}/scene.json" "${missing}")
file(COPY_FILE "${sample}/scene.json.meta" "${broken}/scene.json.meta")
string(RANDOM LENGTH 16 nonce)
set(folder "${broken}/missing-light-${nonce}")
execute_process(COMMAND "${tool}" --split 2 1 1 msgpack "${folder}"
  "${broken}/scene.json" "${sample}/crystal.obj" COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${client}" "${folder}" 6a45e7c2-648e-45a2-aef7-d3e22a3b84d9
  TIMEOUT 20 RESULT_VARIABLE code ERROR_VARIABLE detail ENCODING UTF-8)
if(NOT code STREQUAL "1" OR NOT detail MATCHES "场景缺少相机、方向光或模型")
  message(FATAL_ERROR "缺少方向光的场景未按预期退出 (${code}) ${detail}")
endif()
