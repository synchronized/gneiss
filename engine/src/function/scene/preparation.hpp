// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include "function/ecs/component.hpp"
#include "infrastructure/asset/manager.hpp"

namespace gneiss::scene {
// 只有场景实例化需要解析资产。组件的安装仍由 ECS 事务追踪。
class preparation_view;
struct preparation {
  using installer = ecs::component_adapter::installer;
  using callback = caors::task<std::optional<installer>> (*)(const caors::serialization::plan&,
                                                             const caors::value&, asset::manager&,
                                                             asset::variant);
  struct ops_type {
    caors::type_id type{};
    callback prepare{};
  };
  using facade_type = preparation_view;
  static bool validate(const caors::meta::cap::binding<preparation>& value) {
    return value.ops.prepare && value.ops.type;
  }
  template <class T> static ops_type describe() {
    using traits = ecs::component_traits<T>;
    using D = typename traits::description;
    callback fn = [](const caors::serialization::plan& plan, const caors::value& source,
                     asset::manager& assets,
                     std::uint32_t profile) -> caors::task<std::optional<installer>> {
      D d{};
      if (!plan.restore_into(caors::meta::make_any_ref(plan.root_type(), d), source) ||
          !ecs::component_adapter::validate<T>(d))
        co_return std::nullopt;
      auto candidate = co_await traits::prepare_async(std::move(d), assets, profile);
      if (!candidate)
        co_return std::nullopt;
      co_return installer{
          [v = std::move(*candidate)](ecs::transaction& tx, ecs::transaction::pending id) mutable {
            return tx.emplace<T>(id, std::move(v));
          }};
    };

    return {caors::type_id_of<T>(), fn};
  }
};
class preparation_view final : public caors::meta::cap::facade_base<preparation> {
  friend class caors::meta::type;
  using facade_base::facade_base;

public:
  [[nodiscard]] preparation::ops_type operations() const {
    return valid() ? binding_->ops : preparation::ops_type{};
  }
};
}
