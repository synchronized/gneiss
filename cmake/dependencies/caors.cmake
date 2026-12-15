# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Gneiss contributors

include_guard(DIRECTORY)
include("${CMAKE_CURRENT_LIST_DIR}/caors_pin.cmake")
find_package(caors ${gneiss_caors_version} EXACT CONFIG REQUIRED)
# 仅使用同一安装树内的构建工具，避免混用父工程缓存中的另一份包。
file(REAL_PATH "${caors_DIR}/../CaorsBuild" gneiss_build_package)
if(CaorsBuild_DIR)
  file(REAL_PATH "${CaorsBuild_DIR}" gneiss_cached_build_package)
  if(NOT gneiss_cached_build_package STREQUAL gneiss_build_package)
    message(FATAL_ERROR "父工程指定的 CaorsBuild 与 caors 安装来源不一致")
  endif()
endif()
find_package(CaorsBuild ${gneiss_caors_version} EXACT CONFIG REQUIRED
             PATHS "${gneiss_build_package}" NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH)
file(REAL_PATH "${CaorsBuild_DIR}" gneiss_resolved_build_package)
if(NOT gneiss_resolved_build_package STREQUAL gneiss_build_package)
  message(FATAL_ERROR "CaorsBuild 与 caors 安装来源不一致")
endif()

caors_detect_platform(PREFIX gneiss_target)
caors_detect_compiler(PREFIX gneiss_compiler LANGUAGE CXX)

function(gneiss_compile_options name)
  if(gneiss_compiler_ID STREQUAL "MSVC")
    target_compile_options(${name} PRIVATE /utf-8 /W4 /WX)
  endif()
endfunction()
