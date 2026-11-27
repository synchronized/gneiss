// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors
#pragma once
#include "function/scene/world_state.hpp"
#include <gneiss/engine/core/meta/cap/sequence/model.hpp>
#include "value_result.hpp"
#include <gneiss/engine/core/meta/object_type.hpp>
#include <gneiss/engine/core/meta/registration.hpp>
#include <gneiss/engine/function/scene/component_registration.hpp>
#include <stdexcept>
namespace gneiss::test_support {
namespace e = gneiss;
enum class movement_mode { walk, run };
struct movement_settings {
  inline static constexpr std::string_view type_name = "test_movement_settings";
  inline static constexpr e::guid type_guid = e::guid::from_bytes({84, 3});
  float acceleration = 1;
  float maximum = 10;
  bool operator==(const movement_settings&) const = default;
};
struct waypoint {
  static constexpr std::string_view type_name = "test_waypoint";
  static constexpr e::guid type_guid = e::guid::literal("84ea93d2-1d22-4342-9970-d2b48c16f246");
  e::guid uuid;
  float distance{};
  bool operator==(const waypoint&) const = default;
};
}
namespace gneiss::meta {
template <> struct cap::sequence_identity_traits<std::vector<gneiss::test_support::waypoint>> {
  static constexpr bool enabled = true;
  static guid identity(const gneiss::test_support::waypoint& v) { return v.uuid; }
};
}
namespace gneiss::test_support {
struct movement_description
    : e::meta::object_type<movement_description, e::component_description_base> {
  movement_description() = default;
  explicit movement_description(float value) : speed(value) {}
  inline static constexpr std::string_view type_name = "test_movement";
  inline static constexpr e::guid type_guid = e::guid::from_bytes({84, 1});
  float speed = 1;
  movement_mode mode = movement_mode::walk;
  movement_settings settings{};
  std::vector<float> samples{1, 2};
  std::vector<waypoint> waypoints;
  bool operator==(const movement_description& other) const {
    return speed == other.speed && mode == other.mode && settings == other.settings &&
           samples == other.samples && waypoints == other.waypoints;
  }
};
struct movement_component {
  movement_description data;
  std::shared_ptr<int> lifetime = std::make_shared<int>(0);
};
inline auto& state(e::world& world) { return e::state_of(world); }
inline std::uint64_t entity(e::world& world, gneiss::entity_id node) {
  gneiss::entity_id value;
  if (gneiss::test_support::assign_value(world.object(gneiss::entity_id{(node).get()}), value)
          .failed())
    throw std::runtime_error("节点访问失败");
  return value.get();
}
inline e::component_operations<movement_description> operations() {
  return {
      .validate = [](const movement_description& d) -> e::error {
        return d.speed >= 0 && d.settings.acceleration <= d.settings.maximum
                   ? e::error::success
                   : e::error::invalid_argument;
      },
      .install = [](e::component_context& c, const movement_description& d) -> e::error {
        // 模拟运行期安装失败，验证已应用的其他对象能恢复。
        if (d.speed == 13)
          return e::error::invalid_state;
        state(*c.target.owner()).emplace_or_replace<movement_component>(c.target.entity().get(), d);
        return e::error::success;
      },
      .capture = [](e::game_object target) -> e::result<std::optional<movement_description>> {
        auto* value = state(*target.owner()).get<movement_component>(target.entity().get());
        return value ? std::optional{value->data} : std::nullopt;
      },
      .remove =
          [](e::game_object target) {
            return state(*target.owner()).remove<movement_component>(target.entity().get());
          },
      .equal = [](const movement_description& a, const movement_description& b) { return a == b; },
      .properties = e::component_property_operations<movement_description>{}};
}

template <class Registry> inline e::error register_movement_meta(Registry& registry) {
  auto status = e::meta::registration::enumeration<movement_mode>(registry)
                    .value("Walk", movement_mode::walk)
                    .value("Run", movement_mode::run)
                    .commit();
  if (status.failed())
    return status;
  status = e::meta::registration::type<movement_settings>(registry)
               .template property<&movement_settings::acceleration>(e::property_id{1}, "acceleration")
               .template property<&movement_settings::maximum>(e::property_id{2}, "maximum")
               .commit();
  if (status.failed())
    return status;
  status = e::meta::registration::type<waypoint>(registry)
               .template property<&waypoint::uuid>(e::property_id{1}, "uuid")
               .template property<&waypoint::distance>(e::property_id{2}, "distance")
               .commit();
  if (status.failed())
    return status;
  return e::meta::registration::type<movement_description>(registry)
      .template base<e::component_description_base>()
      .template property<&movement_description::speed>(e::property_id{1}, "speed")
      .template property<&movement_description::mode>(e::property_id{2}, "mode")
      .template property<&movement_description::settings>(e::property_id{3}, "settings")
      .template property<&movement_description::samples>(e::property_id{4}, "samples")
      .template property<&movement_description::waypoints>(e::property_id{5}, "waypoints")
      .commit();
}
inline e::error register_movement_meta() {
  auto registry = e::meta::default_registry();
  return register_movement_meta(registry);
}
}
