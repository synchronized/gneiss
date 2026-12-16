# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Gneiss contributors

add_executable(gneiss_io_test "${CMAKE_CURRENT_LIST_DIR}/io.cpp")
target_link_libraries(gneiss_io_test PRIVATE gneiss_vfs)
gneiss_compile_options(gneiss_io_test)
set_target_properties(gneiss_io_test PROPERTIES FOLDER "Tests")
add_test(NAME gneiss_io_test COMMAND gneiss_io_test)
set_tests_properties(gneiss_io_test PROPERTIES TIMEOUT 15 LABELS "io;caors;integration")

if(GNEISS_NATIVE_IO)
  # 仅在测试副本重定向四个文件调用，生产目标不带注入开关。
  add_library(gneiss_fault_backend OBJECT "${root}/engine/src/infrastructure/io/native.cpp")
  target_compile_definitions(gneiss_fault_backend PRIVATE NOMINMAX
    uv_fs_open=probe_open uv_fs_fstat=probe_stat uv_fs_read=probe_read uv_fs_close=probe_close)
  target_link_libraries(gneiss_fault_backend PRIVATE gneiss_foundation uv_a)
  add_executable(gneiss_native_faults "${CMAKE_CURRENT_LIST_DIR}/native_faults.cpp" "${root}/engine/src/infrastructure/io/file.cpp")
  target_compile_definitions(gneiss_native_faults PRIVATE NOMINMAX)
  target_link_libraries(gneiss_native_faults PRIVATE gneiss_fault_backend gneiss_foundation uv_a)
  foreach(name IN ITEMS gneiss_fault_backend gneiss_native_faults)
    gneiss_compile_options(${name})
    set_target_properties(${name} PROPERTIES FOLDER "Tests")
  endforeach()
  add_test(NAME gneiss_native_faults COMMAND gneiss_native_faults)
  set_tests_properties(gneiss_native_faults PROPERTIES TIMEOUT 20 LABELS "io;caors;native")

  add_executable(gneiss_native_pressure "${CMAKE_CURRENT_LIST_DIR}/native_pressure.cpp")
  target_link_libraries(gneiss_native_pressure PRIVATE gneiss_io uv_a)
  target_compile_definitions(gneiss_native_pressure PRIVATE NOMINMAX)
  gneiss_compile_options(gneiss_native_pressure)
  set_target_properties(gneiss_native_pressure PROPERTIES FOLDER "Tests")
  add_test(NAME gneiss_native_pressure COMMAND gneiss_native_pressure)
  set_tests_properties(gneiss_native_pressure PROPERTIES TIMEOUT 15 LABELS "io;caors;native"
    ENVIRONMENT "UV_THREADPOOL_SIZE=1")

  add_executable(gneiss_native_io_test "${CMAKE_CURRENT_LIST_DIR}/native_io.cpp")
  target_link_libraries(gneiss_native_io_test PRIVATE gneiss_application uv_a)
  target_compile_definitions(gneiss_native_io_test PRIVATE NOMINMAX)
  gneiss_compile_options(gneiss_native_io_test)
  set_target_properties(gneiss_native_io_test PROPERTIES FOLDER "Tests")
  add_test(NAME gneiss_native_io_test COMMAND gneiss_native_io_test)
  set_tests_properties(gneiss_native_io_test PROPERTIES TIMEOUT 20 LABELS "io;caors;native")
endif()

if(gneiss_target_SYSTEM STREQUAL "Emscripten")
  add_executable(gneiss_browser_io "${CMAKE_CURRENT_LIST_DIR}/browser_io.cpp")
  target_link_libraries(gneiss_browser_io PRIVATE gneiss_application)
  target_link_options(gneiss_browser_io PRIVATE "-sALLOW_MEMORY_GROWTH=1" "-sASSERTIONS=1" "--profiling-funcs")
  set_target_properties(gneiss_browser_io PROPERTIES FOLDER "Tests")
endif()
