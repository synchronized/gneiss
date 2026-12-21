# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Gneiss contributors

caors_declare_dependency(granit DEFAULTS VERSION 0.80.0
  URL "https://github.com/synchronized/granit/releases/download/v0.80.0/granit-0.80.0.tar.gz"
  SHA256 "b0e04497ac0c0ad9f7f9e12f217280aaf8d47a1ae8045658a376c9e8f7fe6729")
caors_resolve_dependency(granit PREFIX selected_granit VERSION_RANGE "0.80.0...<0.81")
if(NOT gneiss_backend STREQUAL "NONE" AND NOT TARGET granit::gpu)
  get_target_property(core_kind caors::caors TYPE)
  if(core_kind STREQUAL "STATIC_LIBRARY")
    caors_add_dependency(granit OPTIONS BUILD_SHARED_LIBS OFF)
  else()
    caors_add_dependency(granit OPTIONS BUILD_SHARED_LIBS ON)
  endif()
endif()
