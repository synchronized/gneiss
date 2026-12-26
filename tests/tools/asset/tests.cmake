# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Gneiss contributors

if(TARGET gneiss_asset_tools)
  add_executable(gneiss_cook_test "${CMAKE_CURRENT_LIST_DIR}/cook.cpp")
  target_link_libraries(gneiss_cook_test PRIVATE gneiss_application gneiss_asset_tools)
  gneiss_compile_options(gneiss_cook_test)
  if(GNEISS_DEFLATE)
    target_compile_definitions(gneiss_cook_test PRIVATE GNEISS_TEST_DEFLATE)
  endif()
  set_target_properties(gneiss_cook_test PROPERTIES FOLDER "Tests")
  add_test(NAME gneiss_cook_test COMMAND gneiss_cook_test)
  add_test(NAME gneiss_assetc_cli COMMAND "${CMAKE_COMMAND}"
           "-Dfixtures=$<TARGET_FILE:gneiss_cook_test>" "-Dtool=$<TARGET_FILE:gneiss_assetc>" "-Ddeflate=${GNEISS_DEFLATE}" -P "${CMAKE_CURRENT_LIST_DIR}/assetc.cmake")
  add_test(NAME gneiss_glb_cli COMMAND "${CMAKE_COMMAND}"
           "-Dfixtures=$<TARGET_FILE:gneiss_cook_test>" "-Dtool=$<TARGET_FILE:gneiss_assetc>" -Dcheck_glb=ON -P "${CMAKE_CURRENT_LIST_DIR}/assetc.cmake")
  set_tests_properties(gneiss_cook_test gneiss_assetc_cli gneiss_glb_cli PROPERTIES TIMEOUT 15 LABELS "asset;tools;integration")
endif()
