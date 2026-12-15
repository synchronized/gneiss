# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Gneiss contributors

cmake_minimum_required(VERSION 3.23)
get_filename_component(root "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
set(files "${root}/CMakeLists.txt")
foreach(dir IN ITEMS engine runtime cmake tests tools/asset tools/assetc)
  file(GLOB_RECURSE inputs "${root}/${dir}/*.h" "${root}/${dir}/*.hpp"
       "${root}/${dir}/*.cpp" "${root}/${dir}/*.cmake" "${root}/${dir}/CMakeLists.txt")
  list(APPEND files ${inputs})
endforeach()
foreach(path IN LISTS files)
  file(STRINGS "${path}" lines)
  foreach(line IN LISTS lines)
    string(TOLOWER "${line}" line)
    if(line MATCHES "^[ \t]*(#[ \t]*include|[a-z_]+[ \t]*[(]|target_)" AND
       line MATCHES "(legacy/|granit::|granit/|[(]granit[ )])")
      message(FATAL_ERROR "基础构建引用旧工程或图形依赖：${path}：${line}")
    endif()
  endforeach()
endforeach()
