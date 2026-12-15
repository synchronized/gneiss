# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Gneiss contributors

add_executable(gneiss_assetc main.cpp)
target_link_libraries(gneiss_assetc PRIVATE gneiss_asset_tools)
gneiss_compile_options(gneiss_assetc)
