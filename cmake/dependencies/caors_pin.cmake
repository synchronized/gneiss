# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Gneiss contributors

set(gneiss_caors_version "0.14.0")
set(gneiss_caors_commit "f5ba64239854061fd66df438feb84ac4a9e3e95e")
set(gneiss_caors_sha256 "0f81af47aaa37bbdcbdcfd7f5057ed8781505492ef0505d0c125432057a68aae")

if(CMAKE_SCRIPT_MODE_FILE STREQUAL CMAKE_CURRENT_LIST_FILE)
  file(SHA256 "${archive}" actual)
  if(NOT actual STREQUAL gneiss_caors_sha256)
    message(FATAL_ERROR "Caors 源码归档摘要不匹配")
  endif()
  message(STATUS "Caors ${gneiss_caors_version} / ${gneiss_caors_commit} / ${actual}")
endif()
