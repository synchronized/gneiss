# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Gneiss contributors

caors_declare_dependency(granit DEFAULTS VERSION 0.81.0
  URL "https://github.com/synchronized/granit/releases/download/v0.81.0/granit-0.81.0.tar.gz"
  SHA256 "36e6b2c803ac690403b2e5edb9a1dd4fa704568a50d7afabfed4718a13558d2f")
caors_resolve_dependency(granit PREFIX selected_granit VERSION_RANGE "0.81.0...<0.82")

# 同一源码只配置一次。父工程已提供部分组件时，由父工程统一选择所需目标。
set(gneiss_granit_runtime OFF)
if(NOT gneiss_backend STREQUAL "NONE")
  set(gneiss_granit_runtime ON)
endif()
if(NOT TARGET granit::gpu AND NOT TARGET granit::shader_tools)
  get_target_property(core_kind caors::caors TYPE)
  set(gneiss_granit_shared OFF)
  if(core_kind STREQUAL "SHARED_LIBRARY")
    set(gneiss_granit_shared ON)
  endif()
  caors_add_dependency(granit OPTIONS
    GRANIT_BUILD_RUNTIME "${gneiss_granit_runtime}"
    GRANIT_BUILD_SHADER_TOOLS "${GNEISS_BUILD_SHADER_TOOLS}"
    BUILD_SHARED_LIBS "${gneiss_granit_shared}")
endif()
if(gneiss_granit_runtime AND NOT TARGET granit::gpu)
  message(FATAL_ERROR "父工程需启用 GRANIT_BUILD_RUNTIME")
endif()
if(GNEISS_BUILD_SHADER_TOOLS AND NOT TARGET granit::shader_tools)
  message(FATAL_ERROR "父工程需启用 GRANIT_BUILD_SHADER_TOOLS")
endif()
