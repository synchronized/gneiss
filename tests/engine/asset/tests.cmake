# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Gneiss contributors

add_executable(gneiss_assets_test "${CMAKE_CURRENT_LIST_DIR}/assets.cpp")
target_link_libraries(gneiss_assets_test PRIVATE gneiss_application)
gneiss_compile_options(gneiss_assets_test)
set_target_properties(gneiss_assets_test PROPERTIES FOLDER "Tests")
add_test(NAME gneiss_assets_test COMMAND gneiss_assets_test)
set_tests_properties(gneiss_assets_test PROPERTIES TIMEOUT 15 LABELS "asset;caors;integration")
