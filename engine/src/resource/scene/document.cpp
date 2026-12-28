// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "graph_codec.h"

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
std::optional<value> placement(const hierarchy_attachment& p) {
  auto parent = p.parent ? detail::write_address(*p.parent) : std::optional{value{}};
  if (!parent)
    return {};
  record_field fields[] = {{"parent", *parent}, {"order", value{p.order}}};
  return *value::record({}, fields);
}
std::optional<hierarchy_attachment> read_placement(const value& v) {
  auto* order = field(v, "order").get_if<std::uint64_t>();
  if (!record(v, 2) || !v.find_field("parent") || !order || *order > UINT32_MAX)
    return {};
  hierarchy_attachment result{{}, static_cast<std::uint32_t>(*order)};
  if (field(v, "parent") != value{}) {
    result.parent = detail::read_address(field(v, "parent"));
    if (!result.parent)
      return {};
  }
  return result;
}
std::optional<value> write_move(const move_object& move) {
  auto parent = move.parent ? detail::write_address(*move.parent) : std::optional{value{}};
  std::optional<value> anchor{value{}};
  bool instance = false;
  if (auto* address = std::get_if<object_address>(&move.anchor))
    anchor = detail::write_address(*address);
  if (auto* ref = std::get_if<prefab_instance_address>(&move.anchor)) {
    anchor = detail::write_address({ref->instance_path, ref->instance_id});
    instance = true;
  }
  auto pos = static_cast<std::uint32_t>(move.position);
  if (!parent || !anchor || pos > 3 || ((pos >= 2) != (*anchor != value{})))
    return {};
  record_field fields[] = {{"parent", *parent},
                           {"position", value{pos}},
                           {"anchor", *anchor},
                           {"instance", value{instance}}};
  return *value::record({}, fields);
}
std::optional<move_object> read_move(const value& v) {
  auto* pos = field(v, "position").get_if<std::uint64_t>();
  auto* instance = field(v, "instance").get_if<bool>();
  if (!record(v, 4) || !pos || *pos > 3 || !instance || !v.find_field("parent") ||
      !v.find_field("anchor"))
    return {};
  move_object move;
  move.position = static_cast<sibling_position>(*pos);
  if (field(v, "parent") != value{}) {
    move.parent = detail::read_address(field(v, "parent"));
    if (!move.parent)
      return {};
  }
  if (*pos < 2) {
    if (*instance || field(v, "anchor") != value{})
      return {};
  } else {
    auto anchor = detail::read_address(field(v, "anchor"));
    if (!anchor)
      return {};
    if (*instance)
      move.anchor = prefab_instance_address{anchor->instance_path, anchor->object_id};
    else
      move.anchor = *anchor;
  }
  return move;
}
std::optional<value> write_action(const override_entry& op) {
  if (auto* patch = std::get_if<property_override>(&op.action)) {
    auto path = caors::encode_value_path(patch->path);
    if (!path || !patch->component || !patch->type)
      return {};
    std::vector<record_field> fields{{"component", value{patch->component}},
                                     {"type", value{patch->type.value()}},
                                     {"path", *path}};
    auto position = [&](caors::sequence_anchor anchor) {
      fields.push_back({"position", value{static_cast<std::uint32_t>(anchor.kind)}});
      fields.push_back({"anchor", value{anchor.relative_to}});
    };
    if (auto* replacement = std::get_if<value>(&patch->action)) {
      fields.push_back({"replace", *replacement});
    } else if (auto* add = std::get_if<insert_element>(&patch->action)) {
      fields.push_back({"insert_element", value{add->element.identity}});
      fields.push_back({"content", add->element.content});
      position(add->anchor);
    } else if (auto* move = std::get_if<move_element>(&patch->action)) {
      fields.push_back({"move_element", value{move->identity}});
      position(move->anchor);
    } else {
      fields.push_back({"remove_element", value{std::get<remove_element>(patch->action).identity}});
    }
    return *value::record({}, fields);
  }
  if (auto* move = std::get_if<hierarchy_attachment>(&op.action))
    return placement(*move);
  if (auto* link = std::get_if<bind_reference>(&op.action)) {
    auto target = detail::write_address(link->target.object);
    if (!target || !link->slot)
      return {};
    record_field fields[] = {{"slot", value{link->slot}},
                             {"object", *target},
                             {"component", value{link->target.component_id}},
                             {"document", value{true}}};
    // 默认基准沿用已有的三字段编码，避免旧工具将文档引用误读为局部引用。
    if (link->origin == reference_origin::local)
      return *value::record({}, std::span{fields}.first(3));
    if (link->origin != reference_origin::document)
      return {};
    return *value::record({}, fields);
  }
  if (auto* move = std::get_if<move_object>(&op.action))
    return write_move(*move);
  if (auto* add = std::get_if<add_object>(&op.action)) {
    auto name = value::text(add->name);
    auto where = write_move(add->placement);
    if (!name || !where || !op.target.instance_path.empty())
      return {};
    record_field fields[] = {
        {"add_object", *name}, {"enabled", value{add->enabled}}, {"placement", *where}};
    return *value::record({}, fields);
  }
  if (auto* add = std::get_if<add_component>(&op.action)) {
    auto& part = add->component;
    record_field fields[] = {{"add_component", value{part.instance_id}},
                             {"type", value{part.type.value()}},
                             {"data", part.data}};
    return *value::record({}, fields);
  }
  if (auto* remove = std::get_if<remove_component>(&op.action)) {
    if (!remove->instance_id)
      return {};
    record_field fields[] = {{"remove_component", value{remove->instance_id}}};
    return *value::record({}, fields);
  }
  if (auto* add = std::get_if<add_prefab_instance>(&op.action)) {
    auto where = write_move(add->placement);
    if (!where || add->source.empty() || !op.target.instance_path.empty())
      return {};
    record_field fields[] = {{"add_instance", value{add->source.id()}}, {"placement", *where}};
    return *value::record({}, fields);
  }
  if (auto* move = std::get_if<move_prefab_instance>(&op.action)) {
    auto where = write_move(move->placement);
    if (!where)
      return {};
    record_field fields[] = {{"move_instance", *where}};
    return *value::record({}, fields);
  }
  if (std::holds_alternative<remove_prefab_instance>(op.action)) {
    record_field fields[] = {{"remove_instance", value{true}}};
    return *value::record({}, fields);
  }
  record_field fields[] = {{"remove_subtree", value{true}}};
  return *value::record({}, fields);
}
std::optional<override_entry> read_override(guid id, const value& v, bool legacy) {
  auto target = detail::read_address(field(v, "target"));
  if (!target || !record(v, v.find_field("dependencies") ? 3 : 2))
    return {};
  const auto& action = field(v, "action");
  auto* component = field(action, "component").get_if<guid>();
  if (component && *component && action.find_field("path")) {
    auto* type = field(action, "type").get_if<guid>();
    auto path = caors::decode_value_path(field(action, "path"));
    if (!type || !*type || !path)
      return {};
    property_override patch{*component, std::move(*path), {}, caors::stable_type_id{*type}};
    if (record(action, 4) && action.find_field("replace")) {
      patch.action = field(action, "replace");
    } else if (legacy) {
      return {};
    } else if (auto* removed = field(action, "remove_element").get_if<guid>();
               record(action, 4) && removed) {
      patch.action = remove_element{*removed};
    } else {
      auto* pos = field(action, "position").get_if<std::uint64_t>();
      auto* relative = field(action, "anchor").get_if<guid>();
      if (!pos || *pos > 3 || !relative) {
        return {};
      }
      caors::sequence_anchor anchor{static_cast<caors::sequence_anchor_kind>(*pos), *relative};
      if (auto* add = field(action, "insert_element").get_if<guid>();
          record(action, 7) && add && action.find_field("content")) {
        patch.action = insert_element{{*add, field(action, "content")}, anchor};
      } else if (auto* move = field(action, "move_element").get_if<guid>();
                 record(action, 6) && move) {
        patch.action = move_element{*move, anchor};
      } else {
        return {};
      }
    }
    return override_entry{id, *target, std::move(patch)};
  }
  const bool document = !legacy && field(action, "document") == value{true};
  if (record(action, document ? 4 : 3) && component) {
    auto* slot = field(action, "slot").get_if<guid>();
    auto object = detail::read_address(field(action, "object"));
    if (!slot || !*slot || !object)
      return {};
    return override_entry{
        id, *target,
        bind_reference{*slot,
                       {*object, *component},
                       document ? reference_origin::document : reference_origin::local}};
  }
  if (!legacy) {
    if (auto* source = field(action, "add_instance").get_if<guid>();
        source && *source && record(action, 2)) {
      auto where = read_move(field(action, "placement"));
      if (!where || !target->instance_path.empty())
        return {};
      return override_entry{id, *target,
                            add_prefab_instance{asset::ref<prefab_asset>{*source}, *where}};
    }
    if (record(action, 1)) {
      if (auto move = read_move(field(action, "move_instance")))
        return override_entry{id, *target, move_prefab_instance{*move}};
      if (field(action, "remove_instance") == value{true})
        return override_entry{id, *target, remove_prefab_instance{}};
    }
    if (auto move = read_move(action))
      return override_entry{id, *target, *move};
    if (auto* name = field(action, "add_object").as_string(); name && record(action, 3)) {
      auto* enabled = field(action, "enabled").get_if<bool>();
      auto where = read_move(field(action, "placement"));
      if (!enabled || !where || !target->instance_path.empty())
        return {};
      return override_entry{id, *target,
                            add_object{std::string(name->data(), name->size()), *enabled, *where}};
    }
    if (auto* part = field(action, "add_component").get_if<guid>();
        part && *part && record(action, 3)) {
      auto* type = field(action, "type").get_if<guid>();
      if (!type || !*type || !action.find_field("data"))
        return {};
      return override_entry{
          id, *target, add_component{{*part, caors::stable_type_id{*type}, field(action, "data")}}};
    }
    if (auto* part = field(action, "remove_component").get_if<guid>();
        part && *part && record(action, 1))
      return override_entry{id, *target, remove_component{*part}};
  }
  if (auto move = read_placement(action))
    return override_entry{id, *target, *move};
  if (record(action, 1) && field(action, "remove_subtree") == value{true})
    return override_entry{id, *target, remove_subtree{}};
  return {};
}
document_result<value> write_overrides(const std::vector<override_entry>& entries) {
  sequence operations;
  for (auto& op : entries) {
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
    sequence deps;
    for (auto dep : op.dependencies)
      deps.push_back({dep, value{}});
    auto ids = value::sequence(identified, deps);
    if (!ids)
      return error(document_error::structure, op.id);
    record_field fields[] = {{"target", *target}, {"action", *action}, {"dependencies", *ids}};
    operations.push_back({op.id, *value::record({}, fields)});
  }
  auto result = value::sequence(identified, operations);
  if (!result)
    return error(document_error::structure);
  return *result;
}
document_result<void> read_overrides(const value& input, std::vector<override_entry>& entries,
                                     std::size_t& budget, bool legacy = false) {
  auto* changes = input.as_sequence();
  if (!changes || changes->mode() != identified || changes->size() > budget)
    return error(document_error::structure);
  budget -= changes->size();
  for (std::size_t changes_index = 0; changes_index < changes->size(); ++changes_index) {
    const auto item_id = *changes->identity_at(changes_index);
    const auto& item = (*changes)[changes_index];
    auto op = read_override(item_id, item, legacy);
    if (!op)
      return error(document_error::structure, item_id);
    if (auto* deps = item.find_field("dependencies")) {
      auto* ids = deps->content.as_sequence();
      if (!ids || ids->mode() != identified || ids->size() > limit)
        return error(document_error::structure, item_id);
      for (std::size_t ids_index = 0; ids_index < ids->size(); ++ids_index) {
        const auto dep_id = *ids->identity_at(ids_index);
        const auto& dep = (*ids)[ids_index];
        if (dep != value{})
          return error(document_error::structure, item_id);
        op->dependencies.push_back(dep_id);
      }
    }
    entries.push_back(std::move(*op));
  }
  return {};
}
}
document_result<value> encode(const author_document& doc) {
  if (auto issue = detail::validate_document(doc))
    return caors::unexpected{*issue};
  auto objects = detail::pack_local(doc.contents.objects);
  if (!objects || doc.contents.prefab_instances.size() > limit ||
      doc.contents.overrides.size() > limit || doc.schemas.size() > limit)
    return error(document_error::structure);
  sequence instances, schemas;
  for (auto& [type, schema] : doc.schemas) {
    auto data = ser::encode_schema(schema);
    if (!type || !data)
      return error(document_error::schema);
    schemas.push_back({type.value(), *data});
  }
  for (auto& item : doc.contents.prefab_instances) {
    auto where = placement(item.placement);
    if (!where || item.source.empty())
      return error(document_error::structure, item.instance_id);
    auto local = write_overrides(item.overrides);
    if (!local)
      return caors::unexpected{local.error()};
    record_field fields[] = {
        {"source", value{item.source.id()}}, {"placement", *where}, {"overrides", *local}};
    instances.push_back({item.instance_id, *value::record({}, fields)});
  }
  auto changes = write_overrides(doc.contents.overrides);
  if (!changes)
    return caors::unexpected{changes.error()};
  sequence order;
  for (auto id : doc.contents.override_order)
    order.push_back({id, value{}});
  auto ordered = value::sequence(identified, order);
  auto sources = value::sequence(identified, instances);
  auto manifest_value = value::sequence(identified, schemas);
  if (!sources || !ordered || !manifest_value)
    return error(document_error::structure);
  record_field fields[] = {
      {"version", value{2u}},       {"order", *ordered}, {"base", value{doc.base.id()}},
      {"schemas", *manifest_value}, {"local", *objects}, {"instances", *sources},
      {"overrides", *changes}};
  return *value::record(doc.kind == document_kind::scene ? scene_tag : prefab_tag, fields);
}
document_result<author_document> read_document(const value& input) {
  auto* root = input.as_record();
  if (!root || (root->type != scene_tag && root->type != prefab_tag))
    return error(document_error::format);
  const bool legacy = field(input, "version") == value{1u};
  if (!legacy && field(input, "version") != value{2u})
    return error(document_error::version);
  auto* base = field(input, "base").get_if<guid>();
  if (root->fields.size() != (legacy ? 6u : 7u) || !base)
    return error(document_error::format);
  author_document out{};
  out.kind = root->type == scene_tag ? document_kind::scene : document_kind::prefab;
  out.base = asset::ref<prefab_asset>{*base};
  auto list = [&](std::string_view key) {
    auto* seq = field(input, key).as_sequence();
    return seq && seq->mode() == identified && seq->size() <= limit ? seq : nullptr;
  };
  auto* schemas = list("schemas");
  auto* instances = list("instances");
  std::size_t budget = limit;
  if (!schemas || !instances)
    return error(document_error::format);
  for (std::size_t schemas_index = 0; schemas_index < schemas->size(); ++schemas_index) {
    const auto item_id = *schemas->identity_at(schemas_index);
    const auto& item = (*schemas)[schemas_index];
    auto schema = ser::decode_schema(item);
    if (!schema)
      return error(document_error::schema, item_id);
    out.schemas.emplace(caors::stable_type_id{item_id}, *schema);
  }
  auto objects = detail::unpack_local(field(input, "local"));
  if (!objects)
    return error(document_error::structure);
  out.contents.objects = std::move(*objects);
  for (std::size_t instances_index = 0; instances_index < instances->size(); ++instances_index) {
    const auto item_id = *instances->identity_at(instances_index);
    const auto& item = (*instances)[instances_index];
    auto* source = field(item, "source").get_if<guid>();
    auto where = read_placement(field(item, "placement"));
    if (!record(item, legacy ? 2 : 3) || !source || !*source || !where)
      return error(document_error::structure, item_id);
    out.contents.prefab_instances.push_back({item_id, asset::ref<prefab_asset>{*source}, *where});
    if (!legacy) {
      auto local = read_overrides(field(item, "overrides"),
                                  out.contents.prefab_instances.back().overrides, budget);
      if (!local)
        return caors::unexpected{local.error()};
    }
  }
  auto decoded = read_overrides(field(input, "overrides"), out.contents.overrides, budget, legacy);
  if (!decoded)
    return caors::unexpected{decoded.error()};
  if (!legacy) {
    auto* order = list("order");
    if (!order)
      return error(document_error::format);
    for (std::size_t order_index = 0; order_index < order->size(); ++order_index) {
      const auto entry_id = *order->identity_at(order_index);
      if ((*order)[order_index] != value{})
        return error(document_error::structure, entry_id);
      out.contents.override_order.push_back(entry_id);
    }
  }
  if (auto issue = detail::validate_document(out))
    return caors::unexpected{*issue};
  return out;
}
}
