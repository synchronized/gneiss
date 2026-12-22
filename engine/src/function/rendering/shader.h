// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include <caors/identity/guid.h>
#include <granit/gpu/shader_library.h>

namespace gneiss::rendering {
// 输入仅借用到返回。按宿主生成的选择键精确匹配图形程序，失败返回空快照。
[[nodiscard]] inline granit::gpu::shader_program
load_graphics_program(std::span<const std::byte> archive, caors::guid shader,
                      std::string_view key = "default", std::span<const std::byte> selection = {}) {
  namespace gpu = granit::gpu;
  if (!shader || key.empty())
    return {};
  auto library = gpu::shader_library::load_archive(archive);
  if (!library.ok())
    return {};
  auto program =
      library.value().find_program({shader.string(), key, gpu::target_shader_format(), selection});
  if (!program || !program->vertex || !program->fragment || program->compute)
    return {};
  auto valid = [](const gpu::shader_artifact& artifact, gpu::shader_stage stage) {
    auto entries = artifact.reflection.entries();
    return entries.size() == 1 && entries.front().stage == stage && !entries.front().name.empty();
  };
  if (!valid(*program->vertex, gpu::shader_stage::vertex) ||
      !valid(*program->fragment, gpu::shader_stage::fragment))
    return {};
  return program;
}
}
