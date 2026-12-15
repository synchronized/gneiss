# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Gneiss contributors

cmake_minimum_required(VERSION 3.23)
project(gneiss_caors_consumer LANGUAGES CXX)
if(PROJECT_IS_TOP_LEVEL)
  enable_testing()
  set_property(GLOBAL PROPERTY USE_FOLDERS ON)
endif()

include("${CMAKE_CURRENT_LIST_DIR}/../../../dependencies/caors_pin.cmake")
find_package(caors ${gneiss_caors_version} EXACT CONFIG REQUIRED)
# 仅使用同一安装树内的构建工具，避免混用父工程缓存中的另一份包。
file(REAL_PATH "${caors_DIR}/../CaorsBuild" build_package)
if(CaorsBuild_DIR)
  file(REAL_PATH "${CaorsBuild_DIR}" cached_build_package)
  if(NOT cached_build_package STREQUAL build_package)
    message(FATAL_ERROR "父工程指定的 CaorsBuild 与 caors 安装来源不一致")
  endif()
endif()
find_package(CaorsBuild ${gneiss_caors_version} EXACT CONFIG REQUIRED
             PATHS "${build_package}" NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH)
file(REAL_PATH "${CaorsBuild_DIR}" resolved_build_package)
if(NOT resolved_build_package STREQUAL build_package)
  message(FATAL_ERROR "CaorsBuild 与 caors 安装来源不一致")
endif()
include("${CaorsBuild_DIR}/caors_testing.cmake")

function(gneiss_caors_test name source)
  add_executable(${name} ${source})
  set_target_properties(${name} PROPERTIES FOLDER "Tests")
  target_compile_features(${name} PRIVATE cxx_std_20)
  target_compile_options(${name} PRIVATE "$<$<CXX_COMPILER_ID:MSVC>:/utf-8;/W4;/WX>")
  target_link_libraries(${name} PRIVATE caors::caors)
  add_test(NAME ${name} COMMAND ${name})
  caors_configure_test(${name} TIMEOUT 30 LABELS caors integration)
endfunction()

gneiss_caors_test(caors_consumer main.cpp)
gneiss_caors_test(gneiss_caors_scene_record scene_record.cpp)

if(NOT TARGET gneiss_scene_data)
  add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/../../../../engine" engine)
endif()
target_link_libraries(gneiss_caors_scene_record PRIVATE gneiss_scene_data)
