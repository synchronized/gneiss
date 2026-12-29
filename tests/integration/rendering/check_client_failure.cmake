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
# 网格组件在场景提交前取得所有材质句柄，缺失登记应在准备阶段失败。
check_missing(material "场景组件恢复失败" ${no_material})
set(no_sky ${inputs})
list(REMOVE_ITEM no_sky "${sample}/sky.ppm")
check_missing(texture "环境纹理加载失败" ${no_sky})

# 原有纯位置网格可以正常打包，但不允许给贴图模型伪造 UV。
set(no_uv ${inputs})
list(REMOVE_ITEM no_uv "${sample}/crystal.obj")
file(WRITE "${broken}/plain.obj" "v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n")
file(COPY_FILE "${sample}/crystal.obj.meta" "${broken}/plain.obj.meta")
check_missing(uv "应用网格变更失败" "${broken}/plain.obj" ${no_uv})

# 两个图元必须提供两个槽。去掉第二个槽后，旧版单槽文档仍能打包。
string(JSON single REMOVE "${original}" "$value" "$value" objects "$value" 4 "$value"
  components "$value" 1 "$value" "$value" data "$value" additional_surfaces)
file(WRITE "${broken}/scene.json" "${single}")
check_missing(slots "应用网格变更失败" "${broken}/scene.json" ${no_light})

# 用单槽网格替换右侧模型，单独验证完整贴图要求有效切线。
set(no_uv ${no_light} "${broken}/scene.json")
list(REMOVE_ITEM no_uv "${sample}/faceted.glb")
file(COPY_FILE "${sample}/faceted.glb.meta" "${broken}/plain.obj.meta")
file(WRITE "${broken}/plain.obj" "v 0 0 0\nv 1 0 0\nv 0 1 0\nvt 0 0\nvt 1 0\nvt 0 1\nf 1/1 2/2 3/3\n")
check_missing(tangent "法线贴图需要有效切线" "${broken}/plain.obj" ${no_uv})
file(WRITE "${broken}/plain.obj" "v 0 0 0\nv 1 0 0\nv 0 1 0\nvt 0 0\nvn 0 0 1\nf 1/1/1 2/1/1 3/1/1\n")
check_missing(degenerate "法线贴图需要有效切线" "${broken}/plain.obj" ${no_uv})

# 模板的固定依赖不完整时，构建阶段就必须拒绝发布。
foreach(missing IN ITEMS surface.slang normal.ppm)
  set(incomplete ${inputs})
  list(REMOVE_ITEM incomplete "${sample}/${missing}")
  string(RANDOM LENGTH 16 nonce)
  set(output "${broken}/incomplete-${nonce}")
  list(LENGTH incomplete count)
  execute_process(COMMAND "${tool}" --slang "${validator}" "${tint}" --split "${count}" 1 1 msgpack
    "${output}" ${incomplete} RESULT_VARIABLE code ERROR_VARIABLE detail ENCODING UTF-8)
  if(NOT code STREQUAL "1" OR NOT detail MATCHES "缺少输入或必需依赖" OR EXISTS "${output}")
    message(FATAL_ERROR "缺失 ${missing} 时未按预期拒绝发布 (${code}) ${detail}")
  endif()
endforeach()
