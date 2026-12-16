// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "resource/scene/graph_codec.hpp"

namespace gneiss::scene {
namespace {
using caors::record_field;
using caors::value;
using sequence = std::vector<caors::sequence_element>;
namespace ser = caors::serialization;
constexpr auto scene_tag = guid::literal("91fd3d6c-3c4f-4fa1-a109-bb522aa7361f");
constexpr auto prefab_tag = guid::literal("c713e1b9-7634-4555-992e-0e5c4fdcbbff");
constexpr auto identified = caors::sequence_mode::identified;
constexpr std::size_t limit = 65536;
auto error(document_error why, guid entry = {}) {
  return caors::unexpected{document_issue{why, {}, entry}};
}
const value& field(const value& v, std::string_view name) {
  static const value missing;
  auto* item = v.find_field(name);
  return item ? item->content : missing;
}
bool record(const value& v, std::size_t size) {
  auto* r = v.as_record();
  return r && !r->type && r->fields.size() == size;
}
std::optional<value> placement(const attachment& p) {
  auto parent = p.parent ? detail::write_address(*p.parent) : std::optional{value{}};
  if (!parent)
    return {};
  record_field fields[] = {{"parent", *parent}, {"order", value{p.order}}};
  return *value::record({}, fields);
}
std::optional<attachment> read_placement(const value& v) {
  auto* order = field(v, "order").get_if<std::uint64_t>();
  if (!record(v, 2) || !v.find_field("parent") || !order || *order > UINT32_MAX)
    return {};
  attachment result{{}, static_cast<std::uint32_t>(*order)};
  if (field(v, "parent") != value{}) {
    result.parent = detail::read_address(field(v, "parent"));
    if (!result.parent)
      return {};
  }
  return result;
}
std::optional<value> write_action(const override_entry& op) {
  if (auto* patch = std::get_if<property_override>(&op.action)) {
    auto path = caors::encode_value_path(patch->path);
    if (!path || !patch->component || !patch->type)
      return {};
    record_field fields[] = {{"component", value{patch->component}},
                             {"type", value{patch->type.value()}},
                             {"path", *path},
                             {"replace", patch->replacement}};
    return *value::record({}, fields);
  }
  if (auto* move = std::get_if<attachment>(&op.action))
    return placement(*move);
  if (auto* link = std::get_if<bind_reference>(&op.action)) {
    auto target = detail::write_address(link->target.object);
    if (!target || !link->slot)
      return {};
    record_field fields[] = {{"slot", value{link->slot}},
                             {"object", *target},
                             {"component", value{link->target.component_id}}};
    return *value::record({}, fields);
  }
  record_field fields[] = {{"remove_subtree", value{true}}};
  return *value::record({}, fields);
}
std::optional<override_entry> read_override(guid id, const value& v) {
  auto target = detail::read_address(field(v, "target"));
  if (!target || !record(v, v.find_field("dependencies") ? 3 : 2))
    return {};
  const auto& action = field(v, "action");
  auto* component = field(action, "component").get_if<guid>();
  if (record(action, 4) && component && *component && action.find_field("replace")) {
    auto* type = field(action, "type").get_if<guid>();
    auto path = caors::decode_value_path(field(action, "path"));
    if (!type || !*type || !path)
      return {};
    return override_entry{id, *target,
                          property_override{*component, std::move(*path), field(action, "replace"),
                                            caors::stable_type_id{*type}}};
  }
  if (record(action, 3) && component) {
    auto* slot = field(action, "slot").get_if<guid>();
    auto object = detail::read_address(field(action, "object"));
    if (!slot || !*slot || !object)
      return {};
    return override_entry{id, *target, bind_reference{*slot, {*object, *component}}};
  }
  if (auto move = read_placement(action))
    return override_entry{id, *target, *move};
  if (record(action, 1) && field(action, "remove_subtree") == value{true})
    return override_entry{id, *target, remove_subtree{}};
  return {};
}
}
document_result<value> encode(const author_document& doc) {
  if (auto issue = detail::validate_document(doc))
    return caors::unexpected{*issue};
  auto objects = detail::pack_local(doc.contents.objects);
  if (!objects || doc.contents.instances.size() > limit || doc.contents.overrides.size() > limit ||
      doc.schemas.size() > limit)
    return error(document_error::structure);
  sequence instances, operations, schemas;
  for (auto& [type, schema] : doc.schemas) {
    auto data = ser::encode_schema(schema);
    if (!type || !data)
      return error(document_error::schema);
    schemas.push_back({type.value(), *data});
  }
  for (auto& item : doc.contents.instances) {
    auto where = placement(item.placement);
    if (!where || item.source.empty())
      return error(document_error::structure, item.instance_id);
    record_field fields[] = {{"source", value{item.source.id()}}, {"placement", *where}};
    instances.push_back({item.instance_id, *value::record({}, fields)});
  }
  for (auto& op : doc.contents.overrides) {
    auto target = detail::write_address(op.target);
    auto action = write_action(op);
    if (!target || !action)
      return error(document_error::structure, op.id);
    if (op.dependencies.empty()) {
      record_field fields[] = {{"target", *target}, {"action", *action}};
      operations.push_back({op.id, *value::record({}, fields)});
      continue;
    }
    if (op.dependencies.size() > limit)
      return error(document_error::structure, op.id);
    decltype(operations) deps;
    for (auto dep : op.dependencies)
      deps.push_back({dep, value{}});
    auto ids = value::sequence(identified, deps);
    if (!ids)
      return error(document_error::structure, op.id);
    record_field fields[] = {{"target", *target}, {"action", *action}, {"dependencies", *ids}};
    operations.push_back({op.id, *value::record({}, fields)});
  }
  auto sources = value::sequence(identified, instances);
  auto changes = value::sequence(identified, operations);
  auto manifest_value = value::sequence(identified, schemas);
  if (!sources || !changes || !manifest_value)
    return error(document_error::structure);
  record_field fields[] = {{"version", value{1u}},       {"base", value{doc.base.id()}},
                           {"schemas", *manifest_value}, {"local", *objects},
                           {"instances", *sources},      {"overrides", *changes}};
  return *value::record(doc.kind == document_kind::scene ? scene_tag : prefab_tag, fields);
}
document_result<author_document> read_document(const value& input) {
  auto* root = input.as_record();
  if (!root || (root->type != scene_tag && root->type != prefab_tag))
    return error(document_error::format);
  if (field(input, "version") != value{1u})
    return error(document_error::version);
  auto* base = field(input, "base").get_if<guid>();
  if (root->fields.size() != 6 || !base)
    return error(document_error::format);
  author_document out{};
  out.kind = root->type == scene_tag ? document_kind::scene : document_kind::prefab;
  out.base = asset::ref<prefab_asset>{*base};
  auto list = [&](std::string_view key) {
    auto* seq = field(input, key).as_sequence();
    return seq && seq->mode == identified && seq->elements.size() <= limit ? seq : nullptr;
  };
  auto* schemas = list("schemas");
  auto* instances = list("instances");
  auto* changes = list("overrides");
  if (!schemas || !instances || !changes)
    return error(document_error::format);
  for (auto& item : schemas->elements) {
    auto schema = ser::decode_schema(item.content);
    if (!schema)
      return error(document_error::schema, item.identity);
    out.schemas.emplace(caors::stable_type_id{item.identity}, *schema);
  }
  auto objects = detail::unpack_local(field(input, "local"));
  if (!objects)
    return error(document_error::structure);
  out.contents.objects = std::move(*objects);
  for (auto& item : instances->elements) {
    auto* source = field(item.content, "source").get_if<guid>();
    auto where = read_placement(field(item.content, "placement"));
    if (!record(item.content, 2) || !source || !*source || !where)
      return error(document_error::structure, item.identity);
    out.contents.instances.push_back({item.identity, asset::ref<prefab_asset>{*source}, *where});
  }
  for (auto& item : changes->elements) {
    auto op = read_override(item.identity, item.content);
    if (!op)
      return error(document_error::structure, item.identity);
    if (auto* deps = item.content.find_field("dependencies")) {
      auto* ids = deps->content.as_sequence();
      if (!ids || ids->mode != identified || ids->elements.size() > limit)
        return error(document_error::structure, item.identity);
      for (auto& dep : ids->elements) {
        if (dep.content != value{})
          return error(document_error::structure, item.identity);
        op->dependencies.push_back(dep.identity);
      }
    }
    out.contents.overrides.push_back(std::move(*op));
  }
  if (auto issue = detail::validate_document(out))
    return caors::unexpected{*issue};
  return out;
}
}
