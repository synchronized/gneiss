# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Gneiss contributors

set(gneiss_caors_version "0.15.0")
set(gneiss_caors_commit "9f4dd8b3165a04618d3d00f445a54a4273dd17ef")
set(gneiss_caors_sha256 "126506bea932de19d4a4d7dd335f5327d4a28ed02a1d7c051b0d03b77987814b")

if(CMAKE_SCRIPT_MODE_FILE STREQUAL CMAKE_CURRENT_LIST_FILE)
  file(SHA256 "${archive}" actual)
  if(NOT actual STREQUAL gneiss_caors_sha256)
    message(FATAL_ERROR "Caors 源码归档摘要不匹配")
  endif()
  message(STATUS "Caors ${gneiss_caors_version} / ${gneiss_caors_commit} / ${actual}")
endif()
