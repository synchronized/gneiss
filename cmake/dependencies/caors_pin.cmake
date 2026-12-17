# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Gneiss contributors

set(gneiss_caors_version "0.17.0")
set(gneiss_caors_commit "a52c46849cb59ae4e784d1ff4089bd60cd566fde")
set(gneiss_caors_sha256 "0b18addd82fee86860c2f7426b48f8690af6b7b948775a0e5116042d5fee1af2")

if(CMAKE_SCRIPT_MODE_FILE STREQUAL CMAKE_CURRENT_LIST_FILE)
  file(SHA256 "${archive}" actual)
  if(NOT actual STREQUAL gneiss_caors_sha256)
    message(FATAL_ERROR "Caors 源码归档摘要不匹配")
  endif()
  message(STATUS "Caors ${gneiss_caors_version} / ${gneiss_caors_commit} / ${actual}")
endif()
