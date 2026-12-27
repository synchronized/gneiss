# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Gneiss contributors

add_library(gneiss_asset_command STATIC command.cpp)
target_include_directories(gneiss_asset_command PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(gneiss_asset_command PUBLIC gneiss_asset_tools)
gneiss_compile_options(gneiss_asset_command)

# 与 Granit 共用 CaorsBuild 声明及缓存，解析器只在宿主工具内部使用。
if(TARGET CLI11::CLI11)
  target_link_libraries(gneiss_asset_command PRIVATE CLI11::CLI11)
else()
  caors_declare_dependency(CLI11 DEFAULTS VERSION 2.7.2
    URL "https://codeload.github.com/CLIUtils/CLI11/tar.gz/cbd58a3696887b34c70949aef21a71735a0c2ad5"
    SHA256 729e78cdd45a84aacd665c07566749487e2a9b86116cf059b8d513444d4ea1be)
  caors_cache_source(cli11 NAME CLI11 VERSION_RANGE "2.7.2...<3" MARKER include/CLI/CLI.hpp)
  target_include_directories(gneiss_asset_command SYSTEM PRIVATE "${cli11}/include")
  set_property(TARGET gneiss_asset_command PROPERTY GNEISS_CLI_LICENSE "${cli11}/LICENSE")
endif()
add_executable(gneiss_assetc main.cpp)
target_link_libraries(gneiss_assetc PRIVATE gneiss_asset_command)
gneiss_compile_options(gneiss_assetc)
get_target_property(cli_license gneiss_asset_command GNEISS_CLI_LICENSE)
if(cli_license)
  add_custom_command(TARGET gneiss_assetc POST_BUILD COMMAND "${CMAKE_COMMAND}" -E copy_if_different
    "${cli_license}" "$<TARGET_FILE_DIR:gneiss_assetc>/CLI11-LICENSE.txt" VERBATIM)
endif()
