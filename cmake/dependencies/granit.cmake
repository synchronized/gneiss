# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Gneiss contributors

caors_declare_dependency(granit DEFAULTS VERSION 0.77.1
  URL "https://github.com/synchronized/granit/releases/download/v0.77.1/granit-0.77.1.tar.gz"
  SHA256 "3f2304589244048b4a8342e9c92f437d3be6eef216ddd934cbaf181cf7ed5051")
caors_resolve_dependency(granit PREFIX selected_granit VERSION_RANGE "0.77.1...<0.78")
if(NOT gneiss_backend STREQUAL "NONE" AND NOT TARGET granit::gpu)
  get_target_property(core_kind caors::caors TYPE)
  if(core_kind STREQUAL "STATIC_LIBRARY")
    caors_add_dependency(granit OPTIONS GRANIT_GPU_BACKEND "${gneiss_backend}" BUILD_SHARED_LIBS OFF)
  else()
    caors_add_dependency(granit OPTIONS GRANIT_GPU_BACKEND "${gneiss_backend}")
  endif()
endif()
