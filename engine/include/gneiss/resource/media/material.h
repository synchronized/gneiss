// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include <caors/math/types.h>
#include <gneiss/infrastructure/asset/ref.h>
#include <gneiss/resource/media/layout.h>
#include <map>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace gneiss {
/// 数值参数按模板内的 GUID 关联，类型由默认值决定。
using material_value = std::variant<float, caors::vec4>;
/// 公开名可省略，字段路径独立于公开名，不用字段名替代参数身份。
struct material_parameter {
  caors::guid id;
  std::optional<std::string> name;
  std::string field;
  material_value initial;
};
/// 单绘制项的逻辑模板，字段相对于唯一的片元 Uniform 块。所有字符串和值均自持有。
struct material_template {
  asset::ref<shader_archive> shader;
  std::string program;
  std::vector<material_parameter> parameters;
};
/// 仅存显式覆盖。删除对应键恢复继承，写入与默认值相同的值仍是覆盖。
struct material {
  asset::ref<material_template> base;
  std::map<caors::guid, material_value> overrides;
};
}
