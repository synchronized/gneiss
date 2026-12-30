# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Gneiss contributors

# 复用锁定 Granit 的 SDK 解析规则，优先使用父工程或安装包。
enable_language(C)
if(NOT COMMAND granit_resolve_sdl3 OR NOT TARGET granit_shader_compiler)
  message(FATAL_ERROR "窗口宿主需要 Granit 0.89 源码和 GNEISS_BUILD_SHADER_TOOLS=ON")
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
  COMMAND granit_shader_compiler standard --features forward-renderer,base-color,pbr,post,picking,skinning --target vulkan "${headers}" "${archive}" "${gneiss_validator}"
  DEPENDS ${compiler_deps} ${programs} "${gneiss_validator}" VERBATIM)

add_library(gneiss_client_components STATIC
  "${gneiss_SOURCE_DIR}/runtime/src/client/components.cpp"
  "${gneiss_SOURCE_DIR}/runtime/src/client/compatibility.cpp")
target_include_directories(gneiss_client_components PUBLIC "${gneiss_SOURCE_DIR}/runtime/src/client"
  "${gneiss_SOURCE_DIR}/engine/src/application" "${gneiss_SOURCE_DIR}/engine/src/function/rendering")
target_link_libraries(gneiss_client_components PUBLIC gneiss_scene_data gneiss_world)
gneiss_compile_options(gneiss_client_components)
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
set_target_properties(gneiss_client PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/$<CONFIG>")
