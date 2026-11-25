// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors
#include <gneiss/engine/asset/ref.hpp>
#include <gneiss/engine/core/serialization/json.hpp>
#include <gneiss/engine/resource/texture.hpp>

namespace {
using namespace gneiss;
using slot = asset::ref<texture>;
using contract = asset::cap::reference;
static_assert(std::is_trivially_copyable_v<slot> && sizeof(slot) == sizeof(guid));
template <class V>
concept can_write = requires(V view, guid id) { view.set(id); };
static_assert(!can_write<contract::view_type<meta::access_mode::read_only>>);

bool reference_roundtrip() {
  const auto registry = meta::create_registry();
  if (meta::freeze(registry).failed())
    return false;
  constexpr auto id = guid::literal("12406c34-6380-4df1-b59e-7852848e274a");
  slot field{id};
  const auto facade = meta::resolve<slot>(registry).capability<contract>();
  if (!facade || facade.target_type() != meta::resolve<texture>(registry))
    return false;
  auto bound = facade.bind(meta::view(registry, field));
  if (!bound || !bound->set({}) || field.id() != guid{} || !bound->set(id))
    return false;
  auto captured = bound->as_const().get();
  if (!captured || *captured != id)
    return false;
  const auto copy = field;
  const auto encoded = serialization::json::encode(serialization::write_context{registry}, copy);
  if (!encoded || *encoded != "\"" + id.string() + "\"")
    return false;
  const serialization::read_context reader{registry};
  const auto restored = serialization::json::decode<slot>(reader, *encoded);
  const auto cleared = serialization::json::decode<slot>(reader, "null");
  return restored && *restored == field && cleared && cleared->id().is_nil() &&
         !serialization::json::decode<slot>(reader, "\"bad-id\"");
}
}

int main() { return reference_roundtrip() ? 0 : 1; }
