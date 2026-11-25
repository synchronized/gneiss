// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors
#pragma once
#include <gneiss/engine/asset/manager.hpp>
#include <gneiss/engine/asset/ref.hpp>
#include <gneiss/engine/asset/types/material_parameters.hpp>
#include <gneiss/engine/asset/types/texture.hpp>
#include <gneiss/engine/core/serialization/diagnostic.hpp>

namespace gneiss::asset {
/** 作者值。五个槽位沿用材质槽顺序，空引用保存为 null。 */
struct material_source {
  material_parameters parameters;
  std::array<ref<texture>, 5> textures;
};
/** CPU 材质持有解码时确定的纹理版本；空槽位为空指针。 */
struct material {
  material_parameters parameters;
  std::array<snapshot<texture>, 5> textures;
};
/** 向已登记 Serialization 基础类型的可写注册表添加材质 Schema 和两种 Loader。
 * 首个冲突或注册失败时返回错误。宿主完成其余登记后冻结注册表。 */
[[nodiscard]] GNEISS_ENGINE_API error register_builtin_loaders(const meta::registry_ref& registry);
/** 创建独立且冻结的注册表，供 loose 构建与 Manager 共用材质 Schema 和内置 Loader。 */
[[nodiscard]] GNEISS_ENGINE_API result<meta::registry_ref> create_builtin_loader_registry();
/** 通过指定注册表解码作者值，并校验参数取值；失败时保留字段路径。 */
[[nodiscard]] GNEISS_ENGINE_API result<material_source, serialization::diagnostic>
decode_material_source(const meta::registry_ref&, std::span<const std::byte>);
}
