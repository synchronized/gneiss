// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "graph_codec.h"
#include <algorithm>
#include <caors/integration/math_type_declaration.h>
#include <caors/serialization/json.h>
#include <caors/serialization/messagepack.h>
#include <gneiss/infrastructure/math/detail/pose.h>
#include <gneiss/resource/media/mesh_renderer_description.h>
#include <gneiss/resource/scene/graph.h>
#include <set>

namespace gneiss::scene {
namespace {
namespace ser = caors::serialization;
using caors::sequence_mode;
using caors::value;
constexpr auto positional = sequence_mode::positional;
constexpr auto identified = sequence_mode::identified;
constexpr std::size_t max_objects = 65536, max_path = 64;
bool valid_address(const object_address& address) {
  return address.object_id && address.instance_path.size() <= max_path &&
         std::ranges::none_of(address.instance_path, &guid::is_nil);
}
}
static std::optional<layout> check_graph(const graph& objects, bool single_root, bool author) {
  if (objects.size() > max_objects)
    return {};
  layout result;
  std::size_t remaining = detail::component_limit;

  for (std::size_t i = 0; i < objects.size(); ++i) {
    const auto& object = objects[i];
    if (!valid_address(object.address) || !result.index.emplace(object.address, i).second ||
        object.components.size() > remaining)
      return {};
    remaining -= object.components.size();
    if (author && (!object.address.instance_path.empty() ||
                   (object.parent && !valid_address(*object.parent))))
      return {};
    if (!object.parent)
      result.roots.push_back(i);
    std::set<guid> identities;
    std::set<caors::stable_type_id> types;
    for (auto& c : object.components) {
      if (!c.instance_id || !c.type || !types.insert(c.type).second ||
          !identities.insert(c.instance_id).second)
        return {};
    }
    for (auto& [slot, link] : object.links)
      if (!slot || !valid_address(link.object))
        return {};
    result.ordered.push_back(i);
  }
  if (author)
    return result;
  if (single_root && result.roots.size() != 1)
    return {};
  // 每个对象只有一条父边，沿未访问的链检查环，避免递归深度依赖输入。
  std::vector<unsigned char> marks(objects.size());
  std::vector<std::size_t> depth(objects.size());
  std::vector<std::size_t> chain;
  for (std::size_t start = 0; start < objects.size(); ++start) {
    auto i = start;
    while (marks[i] != 2) {
      if (marks[i] == 1)
        return {};
      marks[i] = 1;
      chain.push_back(i);
      if (!objects[i].parent)
        break;
      auto it = result.index.find(*objects[i].parent);
      if (it == result.index.end())
        return {};
      i = it->second;
    }
    auto level = marks[i] == 2 ? depth[i] + 1 : 0;
    for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
      marks[*it] = 2;
      depth[*it] = level++;
    }
    chain.clear();
  }
  // 从叶子往根连接，每次重挂时父节点尚未挂接，避免长链反复遍历祖先。
  auto earlier = [&](auto a, auto b) {
    return depth[a] != depth[b] ? depth[a] > depth[b] : objects[a].order < objects[b].order;
  };
  std::stable_sort(result.ordered.begin(), result.ordered.end(), earlier);
  std::stable_sort(result.roots.begin(), result.roots.end(), earlier);
  return result;
}
std::optional<layout> validate(const graph& objects, bool single_root) {
  return check_graph(objects, single_root, false);
}
bool resolved_links(const graph& objects) {
  std::set<component_address> targets;
  for (auto& obj : objects) {
    targets.insert(component_address{obj.address, {}});
    for (auto& part : obj.components)
      targets.insert(component_address{obj.address, part.instance_id});
  }
  for (auto& obj : objects)
    for (auto& link : obj.links)
      if (!targets.contains(link.second))
        return false;
  return true;
}
void qualify(object_record& obj, guid instance, const std::optional<object_address>& parent,
             std::uint32_t order) {
  auto prefix = [&](object_address& address) {
    address.instance_path.insert(address.instance_path.begin(), instance);
  };
  prefix(obj.address);
  for (auto& link : obj.links)
    prefix(link.second.object);
  if (obj.parent)
    prefix(*obj.parent);
  else {
    obj.parent = parent;
    obj.order = order;
  }
}
bool append_prefab(graph& target, const prefab_asset& prefab, guid instance,
                   std::optional<object_address> parent, std::uint32_t order) {
  if (!instance || !validate(prefab.objects, true) ||
      target.size() > max_objects - prefab.objects.size())
    return false;
  auto base = validate(target, false);
  if (!base || (parent && !base->index.contains(*parent)))
    return false;
  for (auto& obj : target)
    if (!obj.address.instance_path.empty() && obj.address.instance_path.front() == instance)
      return false;
  graph next = target;
  for (auto obj : prefab.objects) {
    qualify(obj, instance, parent, order);
    next.push_back(std::move(obj));
  }
  if (!validate(next, false))
    return false;
  target.swap(next);
  return true;
}
namespace {
value address_value(const object_address& address) {
  std::vector<caors::sequence_element> path;
  for (auto id : address.instance_path)
    path.push_back({{}, value{id}});
  path.push_back({{}, value{address.object_id}});
  return *value::sequence(positional, path);
}
template <class T> std::optional<value> pack(const T& asset, bool author = false) {
  if (!check_graph(asset.objects, std::is_same_v<T, prefab_asset>, author))
    return {};
  std::vector<caors::sequence_element> records;
  for (auto& obj : asset.objects) {
    std::vector<caors::sequence_element> components;
    for (auto& c : obj.components) {
      caors::record_field fields[] = {{"type", value{c.type.value()}}, {"data", c.data}};
      components.push_back({c.instance_id, *value::record({}, fields)});
    }
    auto name = value::text(obj.name);
    if (!name)
      return {};
    std::vector<caors::sequence_element> links;
    for (auto& [slot, target] : obj.links) {
      caors::record_field entry[] = {{"object", address_value(target.object)},
                                     {"component", value{target.component_id}}};
      links.push_back({slot, *value::record({}, entry)});
    }
    caors::record_field fields[] = {{"links", *value::sequence(identified, links)},
                                    {"address", address_value(obj.address)},
                                    {"parent", obj.parent ? address_value(*obj.parent) : value{}},
                                    {"order", value{obj.order}},
                                    {"name", *name},
                                    {"enabled", value{obj.enabled}},
                                    {"components", *value::sequence(identified, components)}};
    records.push_back({{}, *value::record({}, fields)});
  }
  caors::record_field root[] = {{"objects", *value::sequence(positional, records)}};
  return *value::record(T::type.value(), root);
}
const value& field(const value& record, std::string_view name) {
  static const value missing;
  auto* item = record.find_field(name);
  return item ? item->content : missing;
}
std::optional<object_address> parse_address(const value& v) {
  auto* seq = v.as_sequence();
  if (!seq || seq->mode() != positional || seq->empty() || seq->size() > max_path + 1)
    return {};
  object_address out;
  for (auto& part : seq->values()) {
    auto* id = part.get_if<guid>();
    if (!id || !*id)
      return {};
    out.instance_path.push_back(*id);
  }
  out.object_id = out.instance_path.back();
  out.instance_path.pop_back();
  return out;
}
template <class T> std::optional<T> unpack(const value& root, bool author = false) {
  auto* header = root.as_record();
  auto* records = field(root, "objects").as_sequence();
  if (!header || header->type != T::type.value() || header->fields.size() != 1 || !records ||
      records->mode() != positional || records->size() > max_objects)
    return {};
  T result;
  std::size_t remaining = detail::component_limit;
  for (const auto& v : records->values()) {
    if (!v.as_record() || v.as_record()->type ||
        (v.as_record()->fields.size() != (v.find_field("links") ? 7u : 6u)) ||
        !v.find_field("parent"))
      return {};
    auto address = parse_address(field(v, "address"));
    auto* order = field(v, "order").get_if<std::uint64_t>();
    auto* name = field(v, "name").as_string();
    auto* enabled = field(v, "enabled").get_if<bool>();
    auto* components = field(v, "components").as_sequence();
    if (!address || !order || *order > UINT32_MAX || !name || !enabled || !components ||
        components->mode() != identified || components->size() > remaining)
      return {};
    remaining -= components->size();
    object_record obj{std::move(*address),
                      {},
                      static_cast<std::uint32_t>(*order),
                      std::string(name->data(), name->size()),
                      *enabled,
                      {}};
    if (v.find_field("links")) {
      auto* links = field(v, "links").as_sequence();
      if (!links || links->mode() != identified)
        return {};
      for (std::size_t links_index = 0; links_index < links->size(); ++links_index) {
        const auto link_id = *links->identity_at(links_index);
        const auto& link = (*links)[links_index];
        auto* record = link.as_record();
        auto target = parse_address(field(link, "object"));
        auto* component = field(link, "component").get_if<guid>();
        if (!record || record->type || record->fields.size() != 2 || !target || !component ||
            !obj.links.emplace(link_id, component_address{std::move(*target), *component}).second)
          return {};
      }
    }
    auto& parent = field(v, "parent");
    if (parent != value{}) {
      obj.parent = parse_address(parent);
      if (!obj.parent)
        return {};
    }
    for (std::size_t components_index = 0; components_index < components->size();
         ++components_index) {
      const auto part_id = *components->identity_at(components_index);
      const auto& part = (*components)[components_index];
      auto* record = part.as_record();
      auto* type = field(part, "type").get_if<guid>();
      if (!record || record->type || record->fields.size() != 2 || !type ||
          !part.find_field("data"))
        return {};
      obj.components.push_back({part_id, caors::stable_type_id{*type}, field(part, "data")});
    }
    result.objects.push_back(std::move(obj));
  }
  if (!check_graph(result.objects, std::is_same_v<T, prefab_asset>, author))
    return {};
  return result;
}
template <class T> struct codec {
  static caors::result<T> construct(ser::reader_node input) {
    auto root = input.materialize();
    if (root)
      if (auto result = unpack<T>(*root))
        return std::move(*result);
    return caors::unexpected{caors::error{ser::errc::invalid_argument}};
  }
};
bool scan_components(const graph& objects, const reflection_generation& generation,
                     reference_scan* result, const manifest* project = nullptr) {
  for (auto& object : objects)
    for (auto& c : object.components) {
      if (c.type == caors::declared_stable_type_id<caors::transform>()) {
        auto pose_plan = generation.plan<caors::transform>();
        caors::transform pose;
        if (!pose_plan ||
            !pose_plan->restore_into(caors::meta::make_any_ref(pose_plan->root_type(), pose),
                                     c.data) ||
            !valid_pose(pose))
          return false;
        continue;
      }
      auto* entry = generation.components.find(c.type);
      if (!entry && c.type != mesh_renderer_description::component_type) {
        if (!project || generation.registry.resolve(c.type))
          return false;
        auto schema = project->find(c.type);
        if (schema == project->end() || !schema->second.scan_references(c.data))
          return false;
        continue;
      }
      if (entry && !entry->ops.persistent())
        return false;
      auto description = generation.plans.find(
          entry ? entry->description : generation.registry.resolve<mesh_renderer_description>());
      if (!description)
        return false;
      auto hits = description->scan_references(c.data);
      if (!hits)
        return false;
      if (result)
        for (auto& hit : *hits)
          result->components.push_back({{object.address, c.instance_id}, std::move(hit)});
    }
  return true;
}
template <class T>
std::optional<T> load(const reflection_generation& generation, std::span<const std::byte> bytes,
                      asset::encoding format) {
  if (bytes.empty())
    return {};
  auto plan = generation.plan<T>();
  if (!plan)
    return {};
  auto root = format == asset::encoding::json
                  ? ser::json::decode(
                        std::string_view{reinterpret_cast<const char*>(bytes.data()), bytes.size()})
                  : ser::messagepack::decode(bytes);
  if (!root)
    return {};
  auto built = plan->construct(*root);
  if (!built)
    return {};
  auto* asset = built->template try_cast<T>();
  if (!asset || asset->objects.empty() || !resolved_links(asset->objects))
    return {};
  if (!scan_components(asset->objects, generation, nullptr))
    return {};
  return std::move(*asset);
}
template <class T> bool register_type(caors::meta::registry_builder& builder) {
  return !builder.type<T>(T::type)
              .capability(ser::cap::codec::of<T, codec<T>>())
              .template capability<asset::loader>({asset::loader_ops::document<T, load<T>>()})
              .commit()
              .failed();
}
}
bool validate_cook_graph(const value& root, document_kind kind,
                         const reflection_generation& generation, const manifest& project) {
  auto valid = [&](const auto& asset) {
    return asset && !asset->objects.empty() && resolved_links(asset->objects) &&
           scan_components(asset->objects, generation, nullptr, &project);
  };
  if (kind == document_kind::scene)
    return valid(unpack<scene_asset>(root));
  return kind == document_kind::prefab && valid(unpack<prefab_asset>(root));
}
std::optional<std::vector<schema_component_reference>>
scan_component_references(const graph& objects, const manifest& target_schemas) {
  if (objects.empty() || !validate(objects, false) || !resolved_links(objects))
    return {};
  std::vector<schema_component_reference> result;
  for (const auto& object : objects) {
    for (const auto& component : object.components) {
      auto it = target_schemas.find(component.type);
      if (it == target_schemas.end())
        return {};
      auto hits = it->second.scan_references(component.data);
      if (!hits)
        return {};
      for (auto& hit : *hits)
        result.push_back({{object.address, component.instance_id}, std::move(hit)});
    }
  }
  return result;
}
std::optional<reference_scan> scan_references(const graph& objects,
                                              const reflection_generation& generation) {
  reference_scan result;
  if (objects.empty() || !validate(objects, false) || !resolved_links(objects) ||
      !scan_components(objects, generation, &result))
    return {};
  for (auto& obj : objects)
    for (auto& [slot, target] : obj.links)
      result.links.push_back({obj.address, slot, target});
  return result;
}
namespace detail {
std::optional<value> pack_local(const graph& objects) { return pack(scene_asset{objects}, true); }
std::optional<graph> unpack_local(const value& source) {
  auto data = unpack<scene_asset>(source, true);
  if (!data)
    return {};
  return std::move(data->objects);
}
std::optional<value> write_address(const object_address& address) {
  if (!valid_address(address))
    return {};
  return address_value(address);
}
std::optional<object_address> read_address(const value& source) { return parse_address(source); }
}
std::optional<value> encode(const scene_asset& asset) { return pack(asset); }
std::optional<value> encode(const prefab_asset& asset) { return pack(asset); }
bool register_graphs(caors::meta::registry_builder& builder) {
  return register_type<scene_asset>(builder) && register_type<prefab_asset>(builder);
}
}
