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
function(check_missing label expected)
  string(RANDOM LENGTH 16 nonce)
  set(folder "${broken}/${label}-${nonce}")
  list(LENGTH ARGN count)
  execute_process(COMMAND "${tool}" --slang "${validator}" "${tint}" --split "${count}" 1 1 msgpack
    "${folder}" ${ARGN} COMMAND_ERROR_IS_FATAL ANY)
  execute_process(COMMAND "${client}" "${folder}" 6a45e7c2-648e-45a2-aef7-d3e22a3b84d9
    TIMEOUT 12 RESULT_VARIABLE code ERROR_VARIABLE detail ENCODING UTF-8)
  if(NOT code STREQUAL "1" OR NOT detail MATCHES "${expected}")
    message(FATAL_ERROR "${label} 未按预期退出 (${code}) ${detail}")
  endif()
endfunction()

set(no_light ${inputs})
list(REMOVE_ITEM no_light "${sample}/scene.json")
check_missing(light "场景缺少相机、方向光或模型" "${broken}/scene.json" ${no_light})
set(no_material ${inputs})
list(REMOVE_ITEM no_material "${sample}/azure.json")
check_missing(material "材质或固定依赖加载失败" ${no_material})
set(no_sky ${inputs})
list(REMOVE_ITEM no_sky "${sample}/sky.ppm")
check_missing(texture "环境纹理加载失败" ${no_sky})

# 原有纯位置网格可以正常打包，但不允许给贴图模型伪造 UV。
set(no_uv ${inputs})
list(REMOVE_ITEM no_uv "${sample}/crystal.obj")
file(WRITE "${broken}/plain.obj" "v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n")
file(COPY_FILE "${sample}/crystal.obj.meta" "${broken}/plain.obj.meta")
check_missing(uv "应用网格变更失败" "${broken}/plain.obj" ${no_uv})

# 模板对 Shader 是强依赖，缺失时构建阶段就必须拒绝发布。
set(no_shader ${inputs})
list(REMOVE_ITEM no_shader "${sample}/surface.slang")
string(RANDOM LENGTH 16 nonce)
set(output "${broken}/shader-${nonce}")
list(LENGTH no_shader count)
execute_process(COMMAND "${tool}" --slang "${validator}" "${tint}" --split "${count}" 1 1 msgpack
  "${output}" ${no_shader} RESULT_VARIABLE code ERROR_VARIABLE detail ENCODING UTF-8)
if(NOT code STREQUAL "1" OR NOT detail MATCHES "缺少输入或必需依赖" OR EXISTS "${output}")
  message(FATAL_ERROR "缺失 Shader 时未按预期拒绝发布 (${code}) ${detail}")
endif()
