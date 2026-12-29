# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Gneiss contributors

cmake_minimum_required(VERSION 3.23)
set(args --route "${data}" "${entry}")
set(count 46)
if(DEFINED second)
  set(args --zones "${data}" "${entry}" "${second}")
  if(case STREQUAL "views")
    set(args --views "${data}" "${entry}" "${second}")
  endif()
  set(count 23)
endif()
execute_process(COMMAND "${client}" ${args}
  OUTPUT_VARIABLE log ECHO_OUTPUT_VARIABLE ENCODING UTF-8 COMMAND_ERROR_IS_FATAL ANY)
# 核对实际提交视图的相机位置。提前关闭窗口即使返回零也不能通过。
string(REGEX MATCHALL "route=[AB] step=[0-9]+ models=[0-9]+ eye_z=[0-9.-]+" samples "${log}")
set(expected "route=A step=0 models=${count} eye_z=5.40"
  "route=B step=120 models=${count} eye_z=-6.60" "route=A step=240 models=${count} eye_z=5.40")
if(NOT samples STREQUAL expected)
  message(FATAL_ERROR "地牢往返采样不符")
endif()
if(DEFINED second)
  # 同一份预制体重复实例化时，所有几何共享。两个不同区域仅共享三种几何。
  set(peak 7)
  if(entry STREQUAL second)
    set(peak 5)
  endif()
  string(REGEX MATCHALL "zones step=[0-9]+ objects=[0-9]+ meshes=[0-9]+" zones "${log}")
  set(expected "zones step=0 objects=23 meshes=5" "zones step=16 objects=23 meshes=5" "zones step=20 objects=46 meshes=${peak}"
    "zones step=115 objects=23 meshes=5" "zones step=125 objects=46 meshes=${peak}"
    "zones step=180 objects=46 meshes=${peak}" "zones step=220 objects=23 meshes=5" "zones step=240 objects=23 meshes=5")
  if(case STREQUAL "views")
    list(INSERT expected 3 "zones step=60 objects=46 meshes=7")
    list(INSERT expected 7 "zones step=210 objects=46 meshes=7")
  endif()
  if(NOT zones STREQUAL expected)
    message(FATAL_ERROR "分区对象或共享网格数量不符")
  endif()
endif()
if(DEFINED second AND NOT entry STREQUAL second)
  # 通过已发布的网格快照与材质绑定检查切换。第 180 步 B 区仍在场，排除卸区引起的假阳性。
  set(released 180)
  if(case STREQUAL "views")
    set(released 210)
    if(NOT log MATCHES "views step=60 main=0 preview=1 constrained=1"
        OR NOT log MATCHES "stream step=60 fine=1 texture_bytes=349524"
        OR NOT log MATCHES "views step=110 main=1 preview=1 constrained=0"
        OR NOT log MATCHES "views step=180 main=0 preview=1 constrained=0"
        OR NOT log MATCHES "stream step=180 fine=1 texture_bytes=5592404"
        OR NOT log MATCHES "details step=240 uploads=1 read_bytes=28488 upload_bytes=51552"
        OR NOT log MATCHES "debug 128x96" OR NOT log MATCHES "debug 192x128")
      message(FATAL_ERROR "低频预览或图集预算验收失败")
    endif()
  endif()
  foreach(step IN ITEMS 0 20 ${released} 240)
    if(NOT log MATCHES "stream step=${step} fine=0 texture_bytes=349524")
      message(FATAL_ERROR "第 ${step} 步缺少粗级网格或 256 像素图集")
    endif()
  endforeach()
  if(NOT log MATCHES "stream step=115 fine=1 texture_bytes=5592404")
    message(FATAL_ERROR "靠近楼梯时缺少精细网格或完整 1024 像素图集")
  endif()
  if(case STREQUAL "views")
    return()
  endif()
  execute_process(COMMAND "${client}" --turnback "${data}" "${entry}" "${second}"
    OUTPUT_VARIABLE log ENCODING UTF-8 COMMAND_ERROR_IS_FATAL ANY)
  if(NOT log MATCHES "zones turnback=8" OR NOT log MATCHES "zones step=16 objects=23 meshes=5"
      OR NOT log MATCHES "route=A step=16 models=23 eye_z=5.40")
    message(FATAL_ERROR "折返后分区状态无效 ${log}")
  endif()
  # 缺少 B 区预制体时必须报告失败，最后可用的 A 区不能被提前撤销。
  execute_process(COMMAND "${client}" --zones "${data}" "${entry}" 11111111-1111-4111-8111-111111111111
    OUTPUT_VARIABLE log ERROR_VARIABLE detail RESULT_VARIABLE status ENCODING UTF-8)
  if(NOT status STREQUAL "1" OR NOT detail MATCHES "分区组件恢复失败"
      OR NOT log MATCHES "zones step=20 objects=23 meshes=5")
    message(FATAL_ERROR "分区失败没有保留旧区域 (${status}) ${log} ${detail}")
  endif()
endif()
