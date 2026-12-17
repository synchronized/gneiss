# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Gneiss contributors

add_executable(gneiss_gpu_test gpu.cpp)
target_link_libraries(gneiss_gpu_test PRIVATE gneiss_rendering gneiss_application)
gneiss_compile_options(gneiss_gpu_test)
set_target_properties(gneiss_gpu_test PROPERTIES FOLDER Tests)
if(EMSCRIPTEN)
  target_link_options(gneiss_gpu_test PRIVATE -sALLOW_MEMORY_GROWTH=1 -sSTACK_SIZE=1048576)
else()
  get_target_property(kind granit::gpu TYPE)
  if(WIN32 AND kind STREQUAL "SHARED_LIBRARY")
    add_custom_command(TARGET gneiss_gpu_test POST_BUILD COMMAND "${CMAKE_COMMAND}" -E copy_if_different
      "$<TARGET_FILE:granit::gpu>" "$<TARGET_FILE_DIR:gneiss_gpu_test>" VERBATIM)
  endif()
  add_test(NAME gneiss_gpu_test COMMAND gneiss_gpu_test)
  add_test(NAME gneiss_gpu_disabled COMMAND gneiss_gpu_test --disabled)
  set_tests_properties(gneiss_gpu_test gneiss_gpu_disabled PROPERTIES TIMEOUT 30 LABELS "gpu;integration")
endif()
