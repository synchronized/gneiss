# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Gneiss contributors

include_guard(DIRECTORY)
include("${CMAKE_CURRENT_LIST_DIR}/bootstrap.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/caors_pin.cmake")

caors_declare_dependency(caors DEFAULTS VERSION "${gneiss_caors_version}"
  VERSION_RANGE "0.19...<0.20"
  URL "https://github.com/synchronized/caors-core/releases/download/v${gneiss_caors_version}/caors-${gneiss_caors_version}.tar.gz"
  SHA256 "${gneiss_caors_sha256}")

# 父工程的目标优先。仅显式传入 caors_DIR 时消费安装包。
if(NOT TARGET caors::caors AND caors_DIR)
  find_package(caors 0.19.0 CONFIG REQUIRED PATHS "${caors_DIR}" NO_DEFAULT_PATH)
endif()
if(NOT TARGET caors::caors)
  if(TARGET caors OR TARGET caors_runtime::caors OR TARGET caors::base)
    message(FATAL_ERROR "父工程已有部分 CAORS 目标，请先提供完整的 caors::caors")
  endif()
  caors_add_dependency(caors OPTIONS CAORS_BUILD_TESTING OFF
    CAORS_BUILD_EXAMPLES OFF CAORS_BUILD_BENCHMARKS OFF)
  # caors_add_dependency 默认排除安装。独立构建保留上游 SDK 的安装规则。
  if(PROJECT_IS_TOP_LEVEL)
    get_target_property(src caors::caors SOURCE_DIR)
    get_filename_component(core_root "${src}" DIRECTORY)
    set_property(DIRECTORY "${core_root}" PROPERTY EXCLUDE_FROM_ALL FALSE)
  endif()
endif()

get_target_property(imported caors::caors IMPORTED)
if(imported)
  set(gneiss_core_version "${caors_VERSION}")
  set(gneiss_core_identity "package-${caors_VERSION}")
else()
  get_target_property(src caors::caors SOURCE_DIR)
  get_directory_property(gneiss_core_version DIRECTORY "${src}" DEFINITION PROJECT_VERSION)
  caors_resolve_dependency(caors PREFIX selected VERSION_RANGE "0.19...<0.20")
  if(NOT selected_VERSION VERSION_EQUAL gneiss_core_version)
    message(FATAL_ERROR "CAORS 目标版本与依赖声明不一致")
  endif()
  set(gneiss_core_identity "${selected_VERSION}-${selected_SHA256}")
endif()
if(NOT gneiss_core_version VERSION_GREATER_EQUAL 0.19 OR NOT gneiss_core_version VERSION_LESS 0.20
   OR NOT TARGET caors::math OR NOT TARGET caors::math_serialization)
  message(FATAL_ERROR "需要完整的 caors-core 0.19.x，当前版本 ${gneiss_core_version}")
endif()
caors_detect_platform(PREFIX gneiss_target)
caors_detect_compiler(PREFIX gneiss_compiler LANGUAGE CXX)

# 父工程和安装包可能已经固定后端。以实际目标为准，显式请求不能悄悄失效。
get_target_property(profile_defs caors::profiling INTERFACE_COMPILE_DEFINITIONS)
set(gneiss_profile_backend NONE)
if("CAORS_PROFILE_TRACY" IN_LIST profile_defs)
  set(gneiss_profile_backend TRACY)
  if(DEFINED CAORS_PROFILING_LEVEL AND NOT profile_defs MATCHES "STREQUAL:${CAORS_PROFILING_LEVEL},DETAILED")
    message(FATAL_ERROR "Caors 目标与请求的性能采集等级不一致")
  endif()
endif()
if(DEFINED CAORS_PROFILING_BACKEND AND NOT CAORS_PROFILING_BACKEND STREQUAL gneiss_profile_backend)
  message(FATAL_ERROR "Caors 目标与请求的性能采集后端不一致")
endif()

# Windows 的应用程序目录优先于 PATH，显式部署本次链接的同一个 DLL。
function(gneiss_deploy_caors name)
  # 父工程也会调用此函数，从调用目录可见的目标读取实际配置。
  if(WIN32 AND TARGET Tracy::TracyClient)
    get_target_property(definitions caors::profiling INTERFACE_COMPILE_DEFINITIONS)
    get_target_property(client Tracy::TracyClient TYPE)
    if("CAORS_PROFILE_TRACY" IN_LIST definitions AND client STREQUAL "SHARED_LIBRARY")
      add_custom_command(TARGET ${name} POST_BUILD COMMAND "${CMAKE_COMMAND}" -E copy_if_different
        "$<TARGET_FILE:Tracy::TracyClient>" "$<TARGET_FILE_DIR:${name}>" VERBATIM)
    endif()
  endif()
  get_target_property(runtime caors::caors TYPE)
  if(WIN32 AND runtime STREQUAL "SHARED_LIBRARY")
    add_custom_command(TARGET ${name} POST_BUILD COMMAND "${CMAKE_COMMAND}" -E copy_if_different
      "$<TARGET_FILE:caors::caors>" "$<TARGET_FILE_DIR:${name}>" VERBATIM)
  endif()
endfunction()

function(gneiss_compile_options name)
  if(gneiss_compiler_ID STREQUAL "MSVC")
    target_compile_options(${name} PRIVATE /utf-8 /W4 /WX)
  elseif((gneiss_target_SYSTEM MATCHES "^(Windows|Linux)$" AND gneiss_compiler_ID STREQUAL "Clang"
          AND gneiss_compiler_FRONTEND_VARIANT STREQUAL "GNU")
         OR (gneiss_target_SYSTEM STREQUAL "Linux" AND gneiss_compiler_ID STREQUAL "GNU"))
    target_compile_options(${name} PRIVATE -Wall -Wextra -Werror)
  endif()
  if(NOT ARGV1 STREQUAL "NO_CAORS")
    # 源码和安装包使用一致的第三方头文件边界，不改父工程的目标属性。
    target_include_directories(${name} SYSTEM PRIVATE
      "$<TARGET_PROPERTY:caors::caors,INTERFACE_INCLUDE_DIRECTORIES>")
    get_target_property(kind ${name} TYPE)
    if(kind STREQUAL "EXECUTABLE")
      gneiss_deploy_caors(${name})
    endif()
  endif()
endfunction()
