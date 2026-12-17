# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Gneiss contributors

caors_declare_dependency(granit DEFAULTS VERSION 0.76.0
  URL "https://codeload.github.com/synchronized/granit/tar.gz/9cb23ffb52d4e97638457f23c2dbb9a083e150c8"
  SHA256 "499d95121c742a0bd7f323d5fb1b70c21a5281167694845fdefbfda033c87c4c")
caors_resolve_dependency(granit PREFIX selected_granit VERSION_RANGE "0.76...<0.77")
if(NOT gneiss_backend STREQUAL "NONE" AND NOT TARGET granit::gpu)
  get_target_property(core_kind caors::caors TYPE)
  if(core_kind STREQUAL "STATIC_LIBRARY")
    caors_add_dependency(granit OPTIONS GRANIT_GPU_BACKEND "${gneiss_backend}" BUILD_SHARED_LIBS OFF)
  else()
    caors_add_dependency(granit OPTIONS GRANIT_GPU_BACKEND "${gneiss_backend}")
  endif()
endif()
