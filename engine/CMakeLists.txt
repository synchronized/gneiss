# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Gneiss contributors

# 仅为同源码宿主提供内部接口，不安装或导出。
add_library(gneiss_foundation INTERFACE)
target_include_directories(gneiss_foundation INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_compile_features(gneiss_foundation INTERFACE cxx_std_20)
target_link_libraries(gneiss_foundation INTERFACE caors::caors)
