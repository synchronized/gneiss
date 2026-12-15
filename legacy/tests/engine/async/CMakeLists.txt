# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Gneiss contributors

if(GNEISS_TASK_THREADS AND NOT EMSCRIPTEN)
  add_executable(gneiss_async_range_test range_test.cpp)
  target_include_directories(gneiss_async_range_test PRIVATE "${PROJECT_SOURCE_DIR}/tests")
  target_link_libraries(gneiss_async_range_test PRIVATE gneiss_files)
  target_compile_features(gneiss_async_range_test PRIVATE cxx_std_20)
  gneiss_target_compile_warnings(gneiss_async_range_test)
  gneiss_target_output_directories(gneiss_async_range_test)
  set_target_properties(gneiss_async_range_test PROPERTIES FOLDER "Tests")
  file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/range.bin" "0123456789")
  add_test(NAME gneiss.async.native-range COMMAND gneiss_async_range_test
    "${CMAKE_CURRENT_BINARY_DIR}")
  set_tests_properties(gneiss.async.native-range PROPERTIES TIMEOUT 20 LABELS "cpu;integration")
endif()
