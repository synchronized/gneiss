# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Gneiss contributors

cmake_minimum_required(VERSION 3.23)
execute_process(COMMAND "${client}" --route "${data}" "${entry}"
  OUTPUT_VARIABLE log ENCODING UTF-8 COMMAND_ERROR_IS_FATAL ANY)
message("${log}")
# 核对实际提交视图的相机位置。提前关闭窗口即使返回零也不能通过。
string(REGEX MATCHALL "route=[AB] step=[0-9]+ models=[0-9]+ eye_z=[0-9.-]+" samples "${log}")
set(expected "route=A step=0 models=46 eye_z=5.40"
  "route=B step=120 models=46 eye_z=-6.60" "route=A step=240 models=46 eye_z=5.40")
if(NOT samples STREQUAL expected)
  message(FATAL_ERROR "地牢往返采样不符")
endif()
