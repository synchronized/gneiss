// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include <gneiss/infrastructure/reflection/asset_loaders.h>
#include <gneiss/infrastructure/reflection/components.h>
namespace gneiss {
// 跨异步边界保留整个注册代，计划和属性只在代内借用。
struct reflection_generation {
  caors::meta::registry_ref registry;
  caors::serialization::plan_set_ref plans;
  caors::serialization::data_schema schema;
  asset::catalog loaders;
  ecs::component_catalog components;
  template <class T> [[nodiscard]] auto plan() const& { return plans.find(registry.resolve<T>()); }
};
using generation_ptr = std::shared_ptr<const reflection_generation>;
} // namespace gneiss
