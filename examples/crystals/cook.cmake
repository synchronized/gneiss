# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Gneiss contributors

cmake_minimum_required(VERSION 3.23)
# assetc 不覆盖已有输出。只在构建树中创建独立的临时产物。
string(RANDOM LENGTH 16 nonce)
set(staging "${data}/cook-${nonce}")
file(MAKE_DIRECTORY "${data}")
# GLB 可以生成多个子资产，窗口示例只读取一个分包。
if(NOT DEFINED count)
  list(LENGTH inputs count)
endif()
set(schema "${staging}.json")
execute_process(COMMAND "${exporter}" --export-schema OUTPUT_VARIABLE contract ENCODING UTF-8 COMMAND_ERROR_IS_FATAL ANY)
string(SHA256 expected "${contract}")
file(WRITE "${schema}" "${contract}")
execute_process(COMMAND "${tool}" --schema "${schema}" --schema-sha256 "${expected}"
  --slang "${validator}" "${tint}" --split "${count}" 1 1 msgpack "${staging}"
  ${inputs} COMMAND_ERROR_IS_FATAL ANY)
file(REMOVE "${schema}")
foreach(name IN ITEMS part-0.gnpk assets.gnms)
  file(COPY_FILE "${staging}/${name}" "${data}/${name}")
endforeach()
file(COPY_FILE "${staging}/manifest.txt" "${data}/manifest.txt")
file(REMOVE_RECURSE "${staging}")
