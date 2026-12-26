# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Gneiss contributors

cmake_minimum_required(VERSION 3.23)
project(gneiss_caors_consumer LANGUAGES CXX)
if(PROJECT_IS_TOP_LEVEL)
  enable_testing()
  set_property(GLOBAL PROPERTY USE_FOLDERS ON)
endif()

include("${CMAKE_CURRENT_LIST_DIR}/../../../dependencies/caors.cmake")

get_property(build_modules GLOBAL PROPERTY CAORS_BUILD_MODULE_DIR)
include("${build_modules}/caors_testing.cmake")

function(gneiss_caors_test name source)
  add_executable(${name} ${source})
  set_target_properties(${name} PROPERTIES FOLDER "Tests")
  if(WIN32)
    # 各消费者独立部署运行库，避免并行链接时同时写入同一个 DLL。
    set_target_properties(${name} PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/${name}")
  endif()
  target_compile_features(${name} PRIVATE cxx_std_20)
  gneiss_compile_options(${name})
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
