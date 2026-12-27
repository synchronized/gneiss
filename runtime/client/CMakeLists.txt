# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Gneiss contributors

# 复用锁定 Granit 的 SDK 解析规则，优先使用父工程或安装包。
enable_language(C)
if(NOT COMMAND granit_resolve_sdl3 OR NOT TARGET granit_shader_compiler OR NOT TARGET gneiss_assetc)
  message(FATAL_ERROR "窗口宿主需要 Granit 0.89 源码和 GNEISS_BUILD_SHADER_TOOLS=ON、GNEISS_BUILD_ASSET_TOOLS=ON")
endif()
set(granit_defaults DEFAULTS)
granit_resolve_sdl3(sdl ALLOW_SOURCE)
caors_cache_source(granit_source NAME granit MARKER include/granit/standard/slang/surface.slangh)
set(headers "${granit_source}/include")
file(GLOB programs CONFIGURE_DEPENDS "${headers}/granit/standard/slang/*.slang*")
set(archive "${CMAKE_CURRENT_BINARY_DIR}/standard.grshlib")
set(compiler_deps granit_shader_compiler)
# 共享 Tracy 是 caors.dll 的传递运行依赖。编译和嵌入都必须在工具可运行后执行。
if(WIN32 AND TARGET Tracy::TracyClient AND gneiss_profile_backend STREQUAL "TRACY")
  get_target_property(tracy_type Tracy::TracyClient TYPE)
  if(tracy_type STREQUAL "SHARED_LIBRARY")
    add_custom_target(gneiss_client_compiler_runtime
      COMMAND "${CMAKE_COMMAND}" -E copy_if_different "$<TARGET_FILE:Tracy::TracyClient>"
        "$<TARGET_FILE_DIR:granit_shader_compiler>" DEPENDS granit_shader_compiler Tracy::TracyClient VERBATIM)
    list(APPEND compiler_deps gneiss_client_compiler_runtime)
  endif()
endif()
add_custom_command(OUTPUT "${archive}"
  COMMAND granit_shader_compiler standard --features forward-renderer,base-color,pbr,post --target vulkan "${headers}" "${archive}" "${gneiss_validator}"
  DEPENDS ${compiler_deps} ${programs} "${gneiss_validator}" VERBATIM)

add_library(gneiss_client_components STATIC components.cpp)
target_include_directories(gneiss_client_components PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}"
  "${gneiss_SOURCE_DIR}/engine/src/application" "${gneiss_SOURCE_DIR}/engine/src/function/rendering")
target_link_libraries(gneiss_client_components PUBLIC gneiss_scene_data gneiss_world)
gneiss_compile_options(gneiss_client_components)
add_executable(gneiss_client_assetc assetc.cpp)
set(surface "${headers}/granit/standard/slang/surface.slangh")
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

add_executable(gneiss_client main.cpp)
target_link_libraries(gneiss_client PRIVATE gneiss_client_components gneiss_rendering gneiss_application ${sdl})
granit_embed_shader_library(TARGET gneiss_client INPUT "${archive}"
  OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/generated/standard.h" NAMESPACE gneiss_standard)
gneiss_compile_options(gneiss_client)
if(WIN32)
  foreach(lib IN ITEMS granit::gpu ${sdl})
    get_target_property(kind ${lib} TYPE)
    if(kind STREQUAL "SHARED_LIBRARY")
      add_custom_command(TARGET gneiss_client POST_BUILD COMMAND "${CMAKE_COMMAND}" -E copy_if_different
        "$<TARGET_FILE:${lib}>" "$<TARGET_FILE_DIR:gneiss_client>" VERBATIM)
    endif()
  endforeach()
endif()

set(sample "${CMAKE_CURRENT_SOURCE_DIR}/sample")
set(data "${CMAKE_CURRENT_BINARY_DIR}/$<CONFIG>/scene")
set(inputs)
foreach(file IN ITEMS scene.json crystal.obj faceted.glb surface.slang surface.json azure.json amber.json rose.json sky.ppm azure.ppm textured.json textured.slang
    mapped.json mapped.slang albedo.png orm.ppm normal.ppm emission.ppm)
  list(APPEND inputs "${sample}/${file}")
endforeach()
set(metadata ${inputs})
list(TRANSFORM metadata APPEND ".meta")
add_custom_command(OUTPUT "${data}/assets.gnms" "${data}/part-0.gnpk" "${data}/manifest.txt"
  COMMAND "${CMAKE_COMMAND}" "-Dtool=$<TARGET_FILE:gneiss_client_assetc>" "-Dinputs=${inputs}"
    "-Dvalidator=${gneiss_validator}" "-Dtint=${GRANIT_TINT_EXECUTABLE}" "-Ddata=${data}" -P "${CMAKE_CURRENT_SOURCE_DIR}/cook.cmake"
  DEPENDS gneiss_client_assetc cook.cmake ${inputs} ${metadata} "${gneiss_validator}" "${GRANIT_TINT_EXECUTABLE}" VERBATIM)
add_custom_target(gneiss_client_scene DEPENDS "${data}/assets.gnms" "${data}/part-0.gnpk" "${data}/manifest.txt")
add_dependencies(gneiss_client gneiss_client_scene)
set_target_properties(gneiss_client PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/$<CONFIG>")
if(GNEISS_BUILD_TESTS)
  add_test(NAME gneiss_glb_material COMMAND "${CMAKE_COMMAND}"
    "-Dtool=$<TARGET_FILE:gneiss_client_assetc>" "-Dsample=${sample}"
    "-Dvalidator=${gneiss_validator}" "-Dtint=${GRANIT_TINT_EXECUTABLE}"
    -P "${gneiss_SOURCE_DIR}/tests/integration/rendering/check_glb_material.cmake")
  set_tests_properties(gneiss_glb_material PROPERTIES LABELS "asset;shader;integration" TIMEOUT 60)
  add_test(NAME gneiss_client_present COMMAND gneiss_client --smoke)
  add_test(NAME gneiss_client_prefab COMMAND "${CMAKE_COMMAND}"
    "-Dclient=$<TARGET_FILE:gneiss_client>" "-Dfixtures=$<TARGET_FILE:gneiss_cook_test>"
    "-Dtool=$<TARGET_FILE:gneiss_client_assetc>" "-Dsample=${sample}"
    "-Dvalidator=${gneiss_validator}" "-Dtint=${GRANIT_TINT_EXECUTABLE}"
    -P "${gneiss_SOURCE_DIR}/tests/integration/rendering/check_client_prefab.cmake")
  add_test(NAME gneiss_client_invalid_scene COMMAND "${CMAKE_COMMAND}"
    "-Dclient=$<TARGET_FILE:gneiss_client>" "-Dscene=${data}"
    "-Dtool=$<TARGET_FILE:gneiss_client_assetc>" "-Dsample=${sample}"
    "-Dinputs=${inputs}" "-Dvalidator=${gneiss_validator}" "-Dtint=${GRANIT_TINT_EXECUTABLE}"
    -P "${gneiss_SOURCE_DIR}/tests/integration/rendering/check_client_failure.cmake")
  set_tests_properties(gneiss_client_present gneiss_client_prefab gneiss_client_invalid_scene PROPERTIES LABELS "gpu;window;integration"
    TIMEOUT 60)
endif()
