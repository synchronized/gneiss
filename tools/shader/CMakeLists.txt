# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Gneiss contributors

caors_cache_source(granit_source NAME granit MARKER src/shader_tools/validate.py)

find_program(GRANIT_TINT_EXECUTABLE tint HINTS "${GRANIT_SHADER_TOOLCHAIN_ROOT}/bin" REQUIRED)
find_program(gneiss_validator spirv-val HINTS "$ENV{VULKAN_SDK}/Bin" REQUIRED)
find_package(Python3 REQUIRED COMPONENTS Interpreter)
function(gneiss_add_shader_tool target source)
  add_executable(${target} ${source})
  target_link_libraries(${target} PRIVATE granit::shader_tools ${ARGN})
  gneiss_compile_options(${target})
  if(WIN32)
    add_custom_command(TARGET ${target} POST_BUILD COMMAND "${CMAKE_COMMAND}" -E copy_if_different
      $<TARGET_RUNTIME_DLLS:${target}> "$<TARGET_FILE_DIR:${target}>"
      COMMAND_EXPAND_LISTS VERBATIM)
  endif()
endfunction()

gneiss_add_shader_tool(gneiss_shaderc main.cpp)
configure_file(cook.py cook.py COPYONLY)
configure_file("${granit_source}/src/shader_tools/validate.py" validate.py COPYONLY)
if(TARGET gneiss_asset_tools)
  # 将锁定版本的纯函数和引擎侧资源契约加入宿主源码快照，运行时无需读取源码。
  set(surface_file "${granit_source}/include/granit/standard/slang/surface.slangh")
  file(READ "${surface_file}" surface_module)
  set(effects_file "${granit_source}/include/granit/standard/slang/effects.slangh")
  set(lighting_file "${gneiss_SOURCE_DIR}/engine/src/function/rendering/lighting.slangh")
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${surface_file}" "${effects_file}" "${lighting_file}")
  file(READ "${effects_file}" effects)
  file(READ "${lighting_file}" lighting)
  configure_file(builtin.h.in builtin.h @ONLY)
  add_library(gneiss_shader_program STATIC program.cpp material.cpp)
  target_include_directories(gneiss_shader_program PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
  target_link_libraries(gneiss_shader_program PUBLIC gneiss_asset_tools granit::shader_tools)
  target_include_directories(gneiss_shader_program PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
  gneiss_compile_options(gneiss_shader_program)
  gneiss_add_shader_tool(gneiss_shader_cook asset.cpp gneiss_shader_program)
  if(GNEISS_BUILD_TESTS)
    gneiss_add_shader_tool(gneiss_material_test
      "${gneiss_SOURCE_DIR}/tests/integration/rendering/material.cpp" gneiss_shader_program)
    set_target_properties(gneiss_material_test PROPERTIES FOLDER Tests)
    add_test(NAME gneiss_material_test COMMAND gneiss_material_test
      "${gneiss_validator}" "${GRANIT_TINT_EXECUTABLE}")
    set_tests_properties(gneiss_material_test PROPERTIES LABELS "asset;shader;integration" TIMEOUT 60)
    gneiss_add_shader_tool(gneiss_shader_incremental
      "${gneiss_SOURCE_DIR}/tests/tools/shader/incremental.cpp" gneiss_shader_program)
    set_target_properties(gneiss_shader_incremental PROPERTIES FOLDER Tests)
    add_test(NAME gneiss_shader_incremental COMMAND gneiss_shader_incremental
      "${gneiss_validator}" "${GRANIT_TINT_EXECUTABLE}")
    set_tests_properties(gneiss_shader_incremental PROPERTIES LABELS "asset;shader;integration" TIMEOUT 60)
    add_test(NAME gneiss_shader_archive COMMAND "${Python3_EXECUTABLE}"
      "${gneiss_SOURCE_DIR}/tests/tools/shader/check_archive.py"
      "$<TARGET_FILE:gneiss_shader_cook>" "${gneiss_validator}" "${GRANIT_TINT_EXECUTABLE}")
    set_tests_properties(gneiss_shader_archive PROPERTIES LABELS "asset;shader;integration" TIMEOUT 60)
  endif()
endif()

if(GNEISS_BUILD_TESTS)
  find_program(gneiss_slang slangc HINTS "$ENV{VULKAN_SDK}/Bin")
  find_program(gneiss_dxc dxc HINTS "${GRANIT_SHADER_TOOLCHAIN_ROOT}/bin" "$ENV{VULKAN_SDK}/Bin")
  if(gneiss_slang AND gneiss_dxc)
    add_dependencies(gneiss_shaderc granit_shader_compiler)
    set(build_cases "${Python3_EXECUTABLE}" "${gneiss_SOURCE_DIR}/tests/tools/shader/build_cases.py"
        --standard "$<TARGET_FILE:granit_shader_compiler>" --headers "${granit_source}/include"
        --cooker "${CMAKE_CURRENT_BINARY_DIR}/cook.py"
        --compiler "$<TARGET_FILE:gneiss_shaderc>" --validator "${gneiss_validator}"
        --tint "${GRANIT_TINT_EXECUTABLE}" --slang "${gneiss_slang}" --dxc "${gneiss_dxc}"
        --output "${gneiss_BINARY_DIR}/shader-cases")
    if(TARGET gneiss_shader_cook)
      list(APPEND build_cases --asset "$<TARGET_FILE:gneiss_shader_cook>"
           --material "$<TARGET_FILE:gneiss_material_test>")
    endif()
    add_custom_target(gneiss_shader_cases COMMAND ${build_cases} DEPENDS gneiss_shaderc granit_shader_compiler VERBATIM)
    set_target_properties(gneiss_shader_cases PROPERTIES FOLDER Tests)
    add_test(NAME gneiss_shader_cases COMMAND ${build_cases})
    set_tests_properties(gneiss_shader_cases PROPERTIES LABELS "asset;shader;integration" TIMEOUT 120)
  else()
    message(STATUS "未找到 slangc 或 dxc，未注册 Shader 对照测试")
  endif()
endif()
