// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include "program.h"
#include <gneiss/resource/media/material.h>

namespace gneiss::asset::tools {
enum class material_error {
  wrong_template,
  wrong_program,
  invalid_parameter,
  invalid_override,
  incompatible_layout
};
struct material_diagnostic {
  material_error reason;
  caors::guid template_id, shader, parameter;
  std::string program, field;
  std::optional<granit::gpu::shader_format> target;
};
using material_values = std::map<caors::guid, material_value>;
// 按身份合成完整候选，不改写模板或原覆盖。两个目标的片元接口均须通过。
[[nodiscard]] caors::result<material_values, material_diagnostic>
resolve_material(caors::guid template_id, const material_template& definition,
                 const material& instance, const compiled_shader& shader,
                 std::map<caors::guid, material_binding>* bindings = nullptr);
}
