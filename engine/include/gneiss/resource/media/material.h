// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include <caors/math/types.h>
#include <gneiss/infrastructure/asset/ref.h>
#include <gneiss/resource/media/layout.h>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace gneiss {
/// 非比较采样，边缘钳制。缩小和放大使用相同过滤方式。
enum class sampler_filter : std::uint32_t { nearest = 1, linear = 2 };
/// 参数按模板内的 GUID 关联，纹理保存资产身份，设备对象由渲染端持有。
using material_value = std::variant<float, caors::vec4, asset::ref<texture>, sampler_filter>;
/// 公开名可省略，字段路径独立于公开名，不用字段名替代参数身份。
struct material_parameter {
  caors::guid id;
  std::optional<std::string> name;
  std::string field;
  material_value initial;
};
/// Cooker 生成的同组资源绑定号，分别对应两种目标反射。
struct material_binding {
  std::uint32_t spirv{}, wgsl{};
  bool operator==(const material_binding&) const = default;
};
/// 绘制项按值保存，程序键仅在所属 Shader 内有效。
struct material_pass {
  std::string usage, program;
  bool operator==(const material_pass&) const = default;
};
enum class pass_selection { unique, ordered };
/// 绘制项共享同一个 Shader 和参数布局。所有字符串和值均自持有。
struct material_template {
  asset::ref<shader_archive> shader;
  std::vector<material_pass> passes;
  std::vector<material_parameter> parameters;
  /// 仅构建产物使用。作者源文件不指定物理绑定。
  std::map<caors::guid, material_binding> bindings{};
  /// 位置仅适用于当前模板版本。缺项或默认模式下有歧义时返回空。
  [[nodiscard]] std::vector<std::size_t>
  select(std::string_view usage, pass_selection mode = pass_selection::unique) const {
    std::vector<std::size_t> result;
    for (std::size_t i = 0; i < passes.size(); ++i)
      if (passes[i].usage == usage) {
        if (mode == pass_selection::unique && !result.empty())
          return {};
        result.push_back(i);
      }
    return result;
  }
};
/// 仅存显式覆盖。删除对应键恢复继承，写入与默认值相同的值仍是覆盖。
struct material {
  asset::ref<material_template> base;
  std::map<caors::guid, material_value> overrides;
};
}
