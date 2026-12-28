# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Gneiss contributors

add_executable(gneiss_client_assetc main.cpp)
target_link_libraries(gneiss_client_assetc PRIVATE gneiss_asset_command gneiss_client_components)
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
