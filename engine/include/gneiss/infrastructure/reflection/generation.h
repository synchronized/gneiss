// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include <gneiss/infrastructure/reflection/asset_loaders.h>
#include <gneiss/infrastructure/reflection/components.h>
#include <map>
namespace gneiss {
// 跨异步边界保留整个注册代，计划和属性只在代内借用。
struct reflection_generation {
  caors::meta::registry_ref registry;
  caors::serialization::plan_set_ref plans;
  // 基础场景记录与持久化组件描述的契约均在发布前冻结。描述可由多个组件共享。
  caors::serialization::data_schema schema;
  std::map<caors::stable_type_id, caors::serialization::data_schema> description_schemas;
  asset::catalog loaders;
  ecs::component_catalog components;
  template <class T> [[nodiscard]] auto plan() const& { return plans.find(registry.resolve<T>()); }
};
using generation_ptr = std::shared_ptr<const reflection_generation>;
} // namespace gneiss
