# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Gneiss contributors

caors_declare_dependency(ozz DEFAULTS VERSION 0.17.0
  URL "https://codeload.github.com/guillaumeblanc/ozz-animation/tar.gz/744eb9d99f606eda849acb0b1204f7a3dc20bca1"
  SHA256 a29a8a014b571487d9a6dabebeed57627fc19bf1f0ebf531b0c76384840c3b74)
caors_cache_source(ozz_src NAME ozz VERSION_RANGE "0.17.0...<0.18" MARKER include/ozz/animation/runtime/animation.h)
# 单独编译所需实现，避免上游示例、全局编译选项及安装规则进入宿主。
set(base "${ozz_src}/src/base")
set(anim "${ozz_src}/src/animation")
add_library(ozz_runtime STATIC
  "${base}/memory/allocator.cc" "${base}/platform.cc" "${base}/log.cc"
  "${base}/encode/group_varint.cc" "${base}/io/archive.cc" "${base}/io/stream.cc"
  "${base}/maths/simd_math.cc" "${anim}/runtime/animation.cc" "${anim}/runtime/sampling_job.cc")
target_include_directories(ozz_runtime SYSTEM PUBLIC "${ozz_src}/include" PRIVATE "${ozz_src}/src")
target_compile_features(ozz_runtime PUBLIC cxx_std_17)
add_library(ozz_offline STATIC EXCLUDE_FROM_ALL "${anim}/offline/raw_animation.cc"
  "${anim}/offline/raw_animation_utils.cc" "${anim}/offline/animation_builder.cc")
target_include_directories(ozz_offline PRIVATE "${ozz_src}/src")
target_link_libraries(ozz_offline PUBLIC ozz_runtime)
