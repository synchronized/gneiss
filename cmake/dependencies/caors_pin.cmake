# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Gneiss contributors

set(gneiss_caors_version "0.22.0")
set(gneiss_caors_commit "c30a83631c0e6991bfab312d874bdfa65d4c2ef1")
set(gneiss_caors_sha256 "1b2314efb142d2e70ee5bc8535c106ff8e88ba6130cc746b4dc0da7440434e94")

if(CMAKE_SCRIPT_MODE_FILE STREQUAL CMAKE_CURRENT_LIST_FILE)
  file(SHA256 "${archive}" actual)
  if(NOT actual STREQUAL gneiss_caors_sha256)
    message(FATAL_ERROR "Caors 源码归档摘要不匹配")
  endif()
  message(STATUS "Caors ${gneiss_caors_version} / ${gneiss_caors_commit} / ${actual}")
endif()
