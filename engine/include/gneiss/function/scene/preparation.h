// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include <gneiss/function/ecs/component.h>
#include <gneiss/infrastructure/asset/manager.h>

namespace gneiss::scene {
// 只有场景实例化需要解析资产。组件的安装仍由 ECS 事务追踪。
class preparation_view;
struct preparation {
  using descriptor = ecs::component_catalog::descriptor;
  using candidate = ecs::component_adapter::candidate;
  using callback = caors::task<std::optional<candidate>> (*)(const descriptor&,
                                                             const caors::serialization::plan&,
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
    callback fn = [](const descriptor& entry, const caors::serialization::plan& plan,
                     const caors::value& source, asset::manager& assets,
                     std::uint32_t profile) -> caors::task<std::optional<candidate>> {
      D d{};
      if (!plan.restore_into(caors::meta::make_any_ref(plan.root_type(), d), source) ||
          !ecs::component_adapter::validate<T>(d))
        co_return std::nullopt;
      auto result = co_await traits::prepare_async(std::move(d), assets, profile);
      if (!result)
        co_return std::nullopt;
      co_return ecs::component_adapter::prepare<T>(entry, std::move(*result));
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
