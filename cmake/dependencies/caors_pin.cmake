# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Gneiss contributors

set(gneiss_caors_version "0.19.1")
set(gneiss_caors_commit "18ae700fa186010cee09b6cde27b49b43b77e9b6")
set(gneiss_caors_sha256 "1ba55d3341b943b9f534c39f8143fb59b98b1182c4639187ddcf55921c37be4f")

if(CMAKE_SCRIPT_MODE_FILE STREQUAL CMAKE_CURRENT_LIST_FILE)
  file(SHA256 "${archive}" actual)
  if(NOT actual STREQUAL gneiss_caors_sha256)
    message(FATAL_ERROR "Caors 源码归档摘要不匹配")
  endif()
  message(STATUS "Caors ${gneiss_caors_version} / ${gneiss_caors_commit} / ${actual}")
endif()
