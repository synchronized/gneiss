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
