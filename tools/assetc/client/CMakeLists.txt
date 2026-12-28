# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Gneiss contributors

add_executable(gneiss_client_assetc main.cpp)
caors_cache_source(granit_source NAME granit MARKER include/granit/standard/slang/surface.slangh)
set(surface "${granit_source}/include/granit/standard/slang/surface.slangh")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${surface}")
file(READ "${surface}" surface_module)
configure_file(surface_module.h.in surface_module.h @ONLY)
target_include_directories(gneiss_client_assetc PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
target_link_libraries(gneiss_client_assetc PRIVATE gneiss_asset_command gneiss_client_components gneiss_shader_program)
if(WIN32)
  add_custom_command(TARGET gneiss_client_assetc POST_BUILD COMMAND "${CMAKE_COMMAND}" -E copy_if_different
    $<TARGET_RUNTIME_DLLS:gneiss_client_assetc> "$<TARGET_FILE_DIR:gneiss_client_assetc>"
    COMMAND_EXPAND_LISTS VERBATIM)
endif()
gneiss_compile_options(gneiss_client_assetc)
get_target_property(cli_license gneiss_asset_command GNEISS_CLI_LICENSE)
if(cli_license)
  add_custom_command(TARGET gneiss_client_assetc POST_BUILD COMMAND "${CMAKE_COMMAND}" -E copy_if_different
    "${cli_license}" "$<TARGET_FILE_DIR:gneiss_client_assetc>/CLI11-LICENSE.txt" VERBATIM)
endif()
