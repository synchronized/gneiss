# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Gneiss contributors

caors_declare_dependency(granit DEFAULTS VERSION 0.77.0
  URL "https://github.com/synchronized/granit/releases/download/v0.77.0/granit-0.77.0.tar.gz"
  SHA256 "35e2b1dbc2e44c1970e55281fd1682062964c5f93bc775a544dd185274aab6b5")
caors_resolve_dependency(granit PREFIX selected_granit VERSION_RANGE "0.77...<0.78")
if(NOT gneiss_backend STREQUAL "NONE" AND NOT TARGET granit::gpu)
  get_target_property(core_kind caors::caors TYPE)
  if(core_kind STREQUAL "STATIC_LIBRARY")
    caors_add_dependency(granit OPTIONS GRANIT_GPU_BACKEND "${gneiss_backend}" BUILD_SHARED_LIBS OFF)
  else()
    caors_add_dependency(granit OPTIONS GRANIT_GPU_BACKEND "${gneiss_backend}")
  endif()
endif()
