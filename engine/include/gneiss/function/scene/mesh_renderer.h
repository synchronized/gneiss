// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include <gneiss/function/ecs/entity_store.h>
#include <gneiss/function/scene/preparation.h>
#include <gneiss/resource/media/mesh_renderer_description.h>
#include <gneiss/resource/media/residency.h>
namespace gneiss {
/// 世界控制域内的网格组件。持有资产需求，句柄不保证已就绪，不持有设备资源。
struct mesh_renderer {
  asset::handle<mesh> geometry;
  asset::handle<material> surface;
  std::vector<asset::handle<material>> additional_surfaces{};

  using change = asset::material_overrides::change;
  using slot_values = std::map<std::size_t, asset::material_overrides>;
  /// 不可变的运行时差异，空指针表示所有槽均继承。提取快照保活旧值。
  std::shared_ptr<const slot_values> overrides{};
  /// Game 域按组件版本修改一个 surface 槽，返回提交后版本。失败或无变化不推进版本。
  /// 仅在所属项目的 World 使用。运行时覆盖不写入场景或预制体。
  static asset::result<ecs::stamp> apply(ecs::entity_store& entities, asset::manager& assets,
                                         ecs::stamp expected, std::size_t slot,
                                         std::span<const change> edits);
};
template <> struct ecs::component_traits<mesh_renderer> {
  using description = mesh_renderer_description;
  static description capture(const mesh_renderer& value) {
    description result{value.geometry.reference(), value.surface.reference()};
    for (auto& slot : value.additional_surfaces)
      result.additional_surfaces.push_back(slot.reference());
    return result;
  }
  static caors::task<std::optional<mesh_renderer>>
  prepare_async(description d, asset::manager& assets, asset::variant profile) {
    auto shape = assets.acquire(d.geometry, profile);
    if (!shape)
      co_return std::nullopt;
    auto first = assets.acquire(d.surface, profile);
    if (!first)
      co_return std::nullopt;
    mesh_renderer result{std::move(*shape), std::move(*first)};
    for (auto ref : d.additional_surfaces) {
      auto slot = assets.acquire(ref, profile);
      if (!slot)
        co_return std::nullopt;
      result.additional_surfaces.push_back(std::move(*slot));
    }
    co_return result;
  }
};
}
