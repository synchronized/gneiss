# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Gneiss contributors

cmake_minimum_required(VERSION 3.23)
# assetc 不覆盖已有输出。只在构建树中创建独立的临时产物。
string(RANDOM LENGTH 16 nonce)
set(staging "${data}/cook-${nonce}")
file(MAKE_DIRECTORY "${data}")
# GLB 可以生成多个子资产。调用方声明每包条数及预期产物数。
if(NOT DEFINED count)
  list(LENGTH inputs count)
endif()
if(NOT DEFINED parts)
  set(parts 1)
endif()
set(schema "${staging}.json")
execute_process(COMMAND "${exporter}" --export-schema OUTPUT_VARIABLE contract ENCODING UTF-8 COMMAND_ERROR_IS_FATAL ANY)
string(SHA256 expected "${contract}")
file(WRITE "${schema}" "${contract}")
execute_process(COMMAND "${tool}" --schema "${schema}" --schema-sha256 "${expected}"
  --slang "${validator}" "${tint}" --split "${count}" 1 1 msgpack "${staging}"
  ${inputs} COMMAND_ERROR_IS_FATAL ANY)
file(REMOVE "${schema}")
file(STRINGS "${staging}/manifest.txt" record REGEX "^GNMS1 ")
if(NOT record MATCHES "^GNMS1 ${parts} ")
  message(FATAL_ERROR "实际分包数量与构建目标不符，预期 ${parts}，得到 ${record}")
endif()
math(EXPR last "${parts} - 1")
foreach(i RANGE 0 ${last})
  file(COPY_FILE "${staging}/part-${i}.gnpk" "${data}/part-${i}.gnpk")
endforeach()
foreach(name IN ITEMS assets.gnms manifest.txt)
  file(COPY_FILE "${staging}/${name}" "${data}/${name}")
endforeach()
file(REMOVE_RECURSE "${staging}")
