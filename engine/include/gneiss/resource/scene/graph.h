// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include <caors/meta/registry_builder.h>
#include <gneiss/infrastructure/reflection/generation.h>
#include <map>
#include <string>

namespace gneiss::scene {
using caors::guid;
struct object_address {
  std::vector<guid> instance_path;
  guid object_id;
  auto operator<=>(const object_address&) const = default;
};
/// local 从声明值的实例解析，document 从声明文档根解析。嵌套展开保留声明基准。
enum class reference_origin { local, document };
/// 自持有的相对引用。解析前不能把 address 当作场景内的规范地址。
struct object_reference {
  reference_origin origin{reference_origin::local};
  object_address address;
  auto operator<=>(const object_reference&) const = default;
};
struct component_address {
  object_address object;
  guid component_id;
  auto operator<=>(const component_address&) const = default;
};
struct component_record {
  guid instance_id;
  caors::stable_type_id type;
  caors::value data;
  bool operator==(const component_record&) const = default;
};
struct object_record {
  object_address address;
  std::optional<object_address> parent;
  std::uint32_t order{};
  std::string name;
  bool enabled{true};
  std::vector<component_record> components;
  // 组件身份为空时指向对象。展开图中的目标均为文档规范地址。
  std::map<guid, component_address> links{};
  bool operator==(const object_record&) const = default;
};
using graph = std::vector<object_record>;
struct scene_asset {
  static constexpr auto type =
      caors::stable_type_id::literal("724e8b5d-52b6-4d41-a081-f3ce6252f45f");
  graph objects;
};
struct prefab_asset {
  static constexpr auto type =
      caors::stable_type_id::literal("3a6c2bf3-9cef-49d0-bbeb-bcec78d0c327");
  graph objects;
};
// 展开后的作者地址与记录顺序分离。相同顺序值按原始记录顺序稳定排列。
struct layout {
  std::map<object_address, std::size_t> index;
  std::vector<std::size_t> ordered;
  std::vector<std::size_t> roots;
};
[[nodiscard]] std::optional<layout> validate(const graph& objects, bool single_root);
void qualify(object_record&, guid instance, const std::optional<object_address>& parent,
             std::uint32_t order);
[[nodiscard]] bool append_prefab(graph& target, const prefab_asset& prefab, guid instance,
                                 std::optional<object_address> parent = {},
                                 std::uint32_t order = 0);
[[nodiscard]] std::optional<caors::value> encode(const scene_asset&);
[[nodiscard]] std::optional<caors::value> encode(const prefab_asset&);
[[nodiscard]] bool resolved_links(const graph&);
bool register_transforms(caors::meta::registry_builder&, ecs::component_ops ops = {});
bool register_graphs(caors::meta::registry_builder&);
}
