# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Gneiss contributors

set(gneiss_caors_version "0.20.1")
set(gneiss_caors_commit "fa9af1ead24876e960e42be0fd8f1b1f671c7298")
set(gneiss_caors_sha256 "a8fd6e406c015d19e40b912816732b7b2c2bccf4a5b2a74fcb8dc5f707265635")

if(CMAKE_SCRIPT_MODE_FILE STREQUAL CMAKE_CURRENT_LIST_FILE)
  file(SHA256 "${archive}" actual)
  if(NOT actual STREQUAL gneiss_caors_sha256)
    message(FATAL_ERROR "Caors 源码归档摘要不匹配")
  endif()
  message(STATUS "Caors ${gneiss_caors_version} / ${gneiss_caors_commit} / ${actual}")
endif()
