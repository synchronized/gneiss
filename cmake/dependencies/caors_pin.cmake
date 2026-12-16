# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Gneiss contributors

set(gneiss_caors_version "0.16.0")
set(gneiss_caors_commit "1b31467666c6b8b95886963f1af23ee9c5ced1f0")
set(gneiss_caors_sha256 "2309a360ffe2eba776b09f317b7ce5974ad32d8b327468159b5744dbb334d521")

if(CMAKE_SCRIPT_MODE_FILE STREQUAL CMAKE_CURRENT_LIST_FILE)
  file(SHA256 "${archive}" actual)
  if(NOT actual STREQUAL gneiss_caors_sha256)
    message(FATAL_ERROR "Caors 源码归档摘要不匹配")
  endif()
  message(STATUS "Caors ${gneiss_caors_version} / ${gneiss_caors_commit} / ${actual}")
endif()
