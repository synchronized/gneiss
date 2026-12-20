# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Gneiss contributors

set(gneiss_caors_version "0.19.0")
set(gneiss_caors_commit "b9ce2f43d12f9b3ec3eb5bbb762f4bb8cb0935a1")
set(gneiss_caors_sha256 "e3bf789609ce3a5f57bff7a91fc150a0e7e555575bba06fc7da6550a4577bdbd")

if(CMAKE_SCRIPT_MODE_FILE STREQUAL CMAKE_CURRENT_LIST_FILE)
  file(SHA256 "${archive}" actual)
  if(NOT actual STREQUAL gneiss_caors_sha256)
    message(FATAL_ERROR "Caors 源码归档摘要不匹配")
  endif()
  message(STATUS "Caors ${gneiss_caors_version} / ${gneiss_caors_commit} / ${actual}")
endif()
