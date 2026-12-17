# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Gneiss contributors

add_library(gneiss_rendering STATIC "${PROJECT_SOURCE_DIR}/engine/src/function/rendering/service.cpp")
target_include_directories(gneiss_rendering PUBLIC "${PROJECT_SOURCE_DIR}/engine/src/function/rendering")
target_link_libraries(gneiss_rendering PUBLIC gneiss_world granit::rendering PRIVATE caors::profiling)
gneiss_compile_options(gneiss_rendering)
