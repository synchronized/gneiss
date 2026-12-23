# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Gneiss contributors

set(gneiss_caors_version "0.20.2")
set(gneiss_caors_commit "88252952e4e2c55a55b05e55d9755028b02f9b7b")
set(gneiss_caors_sha256 "7c092497952ee26a89625fa528c353cafdfd618491379f1d86eeb8c7df71f911")

if(CMAKE_SCRIPT_MODE_FILE STREQUAL CMAKE_CURRENT_LIST_FILE)
  file(SHA256 "${archive}" actual)
  if(NOT actual STREQUAL gneiss_caors_sha256)
    message(FATAL_ERROR "Caors 源码归档摘要不匹配")
  endif()
  message(STATUS "Caors ${gneiss_caors_version} / ${gneiss_caors_commit} / ${actual}")
endif()
