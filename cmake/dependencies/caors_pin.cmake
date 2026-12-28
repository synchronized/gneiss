# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Gneiss contributors

set(gneiss_caors_version "0.24.0")
set(gneiss_caors_commit "98ad2d42cde06c36aa155892f00c94940c4d00d4")
set(gneiss_caors_sha256 "159f44ff1f0eaf65a72ab108544e59f15066849ec0600bab418cf2c2a302612d")

if(CMAKE_SCRIPT_MODE_FILE STREQUAL CMAKE_CURRENT_LIST_FILE)
  file(SHA256 "${archive}" actual)
  if(NOT actual STREQUAL gneiss_caors_sha256)
    message(FATAL_ERROR "Caors 源码归档摘要不匹配")
  endif()
  message(STATUS "Caors ${gneiss_caors_version} / ${gneiss_caors_commit} / ${actual}")
endif()
