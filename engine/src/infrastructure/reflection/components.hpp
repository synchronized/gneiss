// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include <caors/meta/cap/facade_base.h>
#include <caors/serialization/plan_set.h>
#include <optional>
#include <vector>

namespace gneiss::ecs {
class component_adapter;
enum class component_role { runtime, authoring, derived, internal };
// 操作表由类型提供，注册代只索引静态表。持久化单独授权。
class component_ops {
  friend class component_adapter;
  caors::type_id type_{}, description_{};
  const component_adapter* adapter_{};
  component_role role_{};
  bool persistent_{};

public:
  [[nodiscard]] auto description() const { return description_; }
  [[nodiscard]] auto type() const { return type_; }
  [[nodiscard]] auto role() const { return role_; }
  [[nodiscard]] bool persistent() const { return persistent_; }
  [[nodiscard]] const component_adapter* adapter() const { return adapter_; }
};
class component_view;
struct component {
  using ops_type = component_ops;
  using facade_type = component_view;
  static bool validate(const caors::meta::cap::binding<component>& value) {
    return value.ops.adapter() != nullptr;
  }
};
class component_view final : public caors::meta::cap::facade_base<component> {
  friend class caors::meta::type;
  using facade_base::facade_base;

public:
  [[nodiscard]] component_ops operations() const {
    return valid() ? binding_->ops : component_ops{};
  }
};
class component_catalog {
public:
  struct descriptor {
    caors::meta::type type;
    component_ops ops;
    caors::meta::type description;
  };
  [[nodiscard]] const descriptor* find(caors::type_id id) const& {
    for (auto& entry : entries_)
      if (entry.type.id() == id)
        return &entry;
    return nullptr;
  }
  [[nodiscard]] const descriptor* find(caors::stable_type_id id) const& {
    for (auto& entry : entries_)
      if (entry.type.stable_id() == id)
        return &entry;
    return nullptr;
  }
  static std::optional<component_catalog> derive(const caors::meta::registry_ref& registry,
                                                 caors::serialization::plan_set_builder& plans) {
    component_catalog out;
    for (auto type : registry.types()) {
      auto ops = type.capability<component>().operations();
      if (!ops.adapter())
        continue;
      if (!type.stable_id() || ops.type() != type.id() || out.find(type.stable_id()))
        return {};
      auto description = registry.resolve(ops.description());
      if (!description || !description.stable_id() || out.find(type.id()))
        return {};
      bool planned = false;
      for (auto& prior : out.entries_)
        if (prior.ops.persistent() && prior.description.same_context_type(description))
          planned = true;
      using op = caors::serialization::plan_operation;
      if (ops.persistent() && !planned &&
          plans.add_root(description, op::capture | op::restore_into).failed())
        return {};
      out.entries_.push_back({type, ops, description});
    }
    return out;
  }

private:
  std::vector<descriptor> entries_;
};
}
