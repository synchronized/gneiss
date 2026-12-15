# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Gneiss contributors
cmake_minimum_required(VERSION 3.25)
project(gneiss_meta_web LANGUAGES C CXX)
if(NOT EMSCRIPTEN)
  message(FATAL_ERROR "Meta Web 验收须使用 Emscripten 工具链")
endif()
get_filename_component(root "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
set(GNEISS_DEPENDENCY_SOURCE_CACHE_DIR "${root}/vendor/cache" CACHE PATH "锁定依赖的源码缓存")
list(APPEND CMAKE_MODULE_PATH "${root}/cmake/dependencies" "${root}/cmake/targets")
include(GNUInstallDirs)
include(gneiss_utility)
include(libassert)
include(glm)
add_subdirectory("${root}/3rd" third_party EXCLUDE_FROM_ALL)
foreach(module IN ITEMS base math core meta serialization)
  add_subdirectory("${root}/engine/${module}" "${module}")
endforeach()

# 与桌面复用同一套异常和跨线程读取用例。目标链接线程池，保留栈边界检查。
add_library(meta_web_runtime INTERFACE)
target_compile_options(meta_web_runtime INTERFACE -pthread "$<$<COMPILE_LANGUAGE:CXX>:-fexceptions>")
target_link_options(meta_web_runtime INTERFACE -pthread -fexceptions -sPTHREAD_POOL_SIZE=2
  -sINITIAL_MEMORY=67108864 -sSTACK_SIZE=2097152 -sSTACK_OVERFLOW_CHECK=2)
foreach(module IN ITEMS gneiss_base gneiss_math gneiss_data gneiss_meta gneiss_serialization
                        gneiss_serialization_json gneiss_yyjson)
  target_link_libraries(${module} PRIVATE meta_web_runtime)
endforeach()

enable_testing()
foreach(suite IN ITEMS instance container)
  add_executable(meta_${suite} "../meta/${suite}_test.cpp")
  target_link_libraries(meta_${suite} PRIVATE gneiss_serialization_json meta_web_runtime)
  gneiss_target_compile_warnings(meta_${suite})
  set_target_properties(meta_${suite} PROPERTIES FOLDER "Tests")
  add_test(NAME meta.${suite} COMMAND meta_${suite})
  set_tests_properties(meta.${suite} PROPERTIES LABELS "cpu;integration")
endforeach()

# 以独立目标产生类型描述，消费端用生产注册与序列化代码验证静态能力。
add_library(meta_web_fixture STATIC ../meta/capability_fixture.cpp)
include(GenerateExportHeader)
generate_export_header(meta_web_fixture EXPORT_FILE_NAME gneiss_meta_capability_fixture_export.h
  EXPORT_MACRO_NAME GNEISS_CAPABILITY_FIXTURE_API)
target_include_directories(meta_web_fixture PUBLIC "${CMAKE_CURRENT_BINARY_DIR}")
target_link_libraries(meta_web_fixture PUBLIC gneiss_meta PRIVATE meta_web_runtime)
add_executable(meta_capabilities ../meta/type_ops_test.cpp)
target_link_libraries(meta_capabilities PRIVATE meta_web_fixture gneiss_serialization_json meta_web_runtime)
gneiss_target_compile_warnings(meta_web_fixture)
gneiss_target_compile_warnings(meta_capabilities)
set_target_properties(meta_web_fixture meta_capabilities PROPERTIES FOLDER "Tests")
add_test(NAME meta.capabilities COMMAND meta_capabilities)
set_tests_properties(meta.capabilities PROPERTIES LABELS "cpu;integration")
