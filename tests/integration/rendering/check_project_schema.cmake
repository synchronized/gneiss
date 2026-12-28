# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Gneiss contributors

cmake_minimum_required(VERSION 3.23)
string(RANDOM LENGTH 16 nonce)
set(work "${CMAKE_CURRENT_BINARY_DIR}/schema-${nonce}")
file(MAKE_DIRECTORY "${work}")
execute_process(COMMAND "${exporter}" --export-schema OUTPUT_FILE "${work}/project.json"
  COMMAND_ERROR_IS_FATAL ANY)
file(READ "${work}/project.json" schema)
list(GET inputs 0 scene)
list(LENGTH inputs count)

# 示例由通用工具生成。对照原生注册路径，校验完整包和分包索引。
execute_process(COMMAND "${exporter}" --slang "${validator}" "${tint}" --split "${count}"
  1 1 msgpack "${work}/native" ${inputs} COMMAND_ERROR_IS_FATAL ANY)
foreach(name IN ITEMS assets.gnms part-0.gnpk)
  execute_process(COMMAND "${CMAKE_COMMAND}" -E compare_files
    "${work}/native/${name}" "${data}/${name}" COMMAND_ERROR_IS_FATAL ANY)
endforeach()

function(reject label reason)
  execute_process(COMMAND "${tool}" ${ARGN} 1 1 json "${work}/${label}" "${scene}"
    RESULT_VARIABLE code ERROR_VARIABLE detail ENCODING UTF-8)
  if(NOT code STREQUAL "1" OR EXISTS "${work}/${label}" OR NOT detail MATCHES "${reason}")
    message(FATAL_ERROR "${label} 未按预期拒绝 (${code}) ${detail}")
  endif()
endfunction()

reject(unregistered "资产构建失败")
file(SHA256 "${work}/project.json" digest)
# 有效 JSON 且语义相同，字节与指定构建不同也要拒绝。
file(WRITE "${work}/changed.json" "${schema} ")
reject(mismatch "目标构建摘要不匹配" --schema "${work}/changed.json" --schema-sha256 "${digest}")
foreach(args IN ITEMS missing_file invalid_digest)
  set(options --schema-sha256 "${digest}")
  if(args STREQUAL "invalid_digest")
    set(options --schema "${work}/project.json" --schema-sha256 xyz)
  endif()
  execute_process(COMMAND "${tool}" ${options} 1 1 json "${work}/${args}" "${scene}"
    RESULT_VARIABLE code ERROR_QUIET)
  if(NOT code STREQUAL "2" OR EXISTS "${work}/${args}")
    message(FATAL_ERROR "${args} 未按参数错误拒绝")
  endif()
endforeach()
set(camera "81c4ae74-9216-4fd7-a555-f3399c974776")
foreach(label IN ITEMS missing reserved wrong_field)
  if(label STREQUAL "missing")
    string(REPLACE "${camera}" "d58653e1-b4bb-46a6-986f-c5a68554c094" bad "${schema}")
  elseif(label STREQUAL "reserved")
    string(REPLACE "${camera}" "dfd1a24b-c8e4-43b4-8d06-56ebd708387b" bad "${schema}")
  else()
    string(REPLACE "near_distance" "unknown_distance" bad "${schema}")
  endif()
  if(bad STREQUAL schema)
    message(FATAL_ERROR "缺少预期的相机描述")
  endif()
  file(WRITE "${work}/bad.json" "${bad}")
  if(label STREQUAL "reserved")
    reject("${label}" "Schema 无效" --schema "${work}/bad.json")
  else()
    reject("${label}" "资产构建失败" --schema "${work}/bad.json")
  endif()
endforeach()
file(REMOVE_RECURSE "${work}")
