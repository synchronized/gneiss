// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#ifndef GNEISS_SCENE_RECORD_HPP_
#define GNEISS_SCENE_RECORD_HPP_

#include <caors/meta/registry_builder.h>
#include <caors/serialization/plan_set.h>
#include <memory>
#include <optional>
#include <span>
#include <string_view>

namespace gneiss {
struct asset_domain {};
// 注册引用目标需要完整类型。此处只表示网格身份，不持有渲染资源。
struct mesh {};
struct mesh_ref {
  caors::guid id{};
};
struct scene_record {
  int revision{};
  mesh_ref geometry;
};

// 仅冻结已注册的场景根。跨异步边界保留整个注册代，计划和属性只在代内借用。
struct reflection_generation {
  caors::meta::registry_ref registry;
  caors::serialization::plan_set_ref plans;
  caors::serialization::data_schema schema;
  [[nodiscard]] auto scene_plan() const { return plans.find(registry.resolve<scene_record>()); }
};
using generation_ptr = std::shared_ptr<const reflection_generation>;
using register_project = bool (*)(caors::meta::registry_builder&);
[[nodiscard]] generation_ptr build_generation(register_project extend = nullptr);

enum class reference_state { missing, empty, unresolved };
struct decoded_scene {
  scene_record record;
  reference_state geometry;
};

// 本运行时配置拒绝未知字段，不回写作者文档。结果不借用输入或触发加载。
[[nodiscard]] std::optional<decoded_scene> read_scene(const reflection_generation&,
                                                      std::string_view json);
[[nodiscard]] std::optional<decoded_scene> read_scene(const reflection_generation&,
                                                      std::span<const std::byte> bytes);
} // namespace gneiss
#endif
