# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Gneiss contributors

add_library(gneiss_asset_command STATIC command.cpp)
target_include_directories(gneiss_asset_command PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(gneiss_asset_command PUBLIC gneiss_asset_tools)
gneiss_compile_options(gneiss_asset_command)
add_executable(gneiss_assetc main.cpp)
target_link_libraries(gneiss_assetc PRIVATE gneiss_asset_command)
gneiss_compile_options(gneiss_assetc)
