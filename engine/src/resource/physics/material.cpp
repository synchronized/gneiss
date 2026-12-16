// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include <caors/serialization/json.h>
#include <caors/serialization/messagepack.h>
#include <cmath>
#include <gneiss/resource/physics/material_io.h>

namespace gneiss {
namespace ser = caors::serialization;
std::optional<physics_material> read_material(const reflection_generation& generation,
                                              std::span<const std::byte> bytes,
                                              asset::encoding format) {
  auto plan = generation.plan<physics_material>();
  if (!plan || bytes.empty())
    return {};
  auto restore = [&](ser::reader_node root) -> std::optional<physics_material> {
    auto count = root.size();
    physics_material result;
    if (!count || *count != 3 || !root.find("friction") || !root.find("restitution") ||
        !root.find("density") ||
        !plan->restore_into(caors::meta::make_any_ref(plan->root_type(), result), root))
      return {};
    if (!std::isfinite(result.friction) || result.friction < 0 ||
        !std::isfinite(result.restitution) || result.restitution < 0 || result.restitution > 1 ||
        !std::isfinite(result.density) || result.density <= 0)
      return {};
    return result;
  };
  if (format == asset::encoding::json) {
    auto reader = ser::json::open_reader(
        *plan, std::string_view{reinterpret_cast<const char*>(bytes.data()), bytes.size()});
    if (reader)
      return restore((*reader)->root());
  } else if (format == asset::encoding::messagepack) {
    auto reader = ser::messagepack::open_reader(*plan, bytes);
    if (reader)
      return restore((*reader)->root());
  }
  return {};
}
bool register_material(caors::meta::registry_builder& types) {
  return !types
              .type<physics_material>(
                  caors::stable_type_id::literal("80d86d81-32d4-4304-9bd5-d27f556d8584"))
              .property<&physics_material::friction>("friction")(ser::field{.required = true})
              .property<&physics_material::restitution>("restitution")(ser::field{.required = true})
              .property<&physics_material::density>("density")(ser::field{.required = true})
              .capability<asset::loader>(
                  {asset::loader_ops::reflected<physics_material, read_material>()})
              .metadata(ser::record{})
              .commit()
              .failed();
}
}
