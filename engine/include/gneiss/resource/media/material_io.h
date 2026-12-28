// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include <caors/data/value.h>
#include <gneiss/resource/media/material.h>

namespace gneiss {
/// AF05 / AF06 第一版。保留覆盖身份和精确浮点类型，未知格式或非法数据返回空。
[[nodiscard]] std::optional<caors::value> encode_material(const material_template& definition);
[[nodiscard]] std::optional<caors::value> encode_material(const material& instance);
[[nodiscard]] std::optional<material_template> decode_material_template(const caors::value& record);
[[nodiscard]] std::optional<material> decode_material(const caors::value& record);
/// 按绘制项声明读取模板默认值及可选实例覆盖。缺少参数或值不是无符号整数时返回空。
[[nodiscard]] std::optional<std::vector<std::uint32_t>>
feature_tuple(const material_template& definition, const material_pass& pass,
              const material* instance = nullptr);
/// 仅检查已解码的覆盖是否由该模板声明并具有相同的逻辑类型。
[[nodiscard]] bool compatible_overrides(const material_template& definition,
                                        const material& instance);
}
