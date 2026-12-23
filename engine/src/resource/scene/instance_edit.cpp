// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "graph_codec.h"
#include <algorithm>
#include <set>

namespace gneiss::scene {
namespace {
using role = address_role;
bool inside(const object_address& address, guid id) {
  return !address.instance_path.empty() && address.instance_path.front() == id;
}
bool instance_action(const override_entry& op) {
  return std::holds_alternative<add_prefab_instance>(op.action) ||
         std::holds_alternative<move_prefab_instance>(op.action) ||
         std::holds_alternative<remove_prefab_instance>(op.action);
}
// 合成、扫描及编辑共用同一份地址字段清单。组件 ID、槽 ID 和资产 ID 不参与对象重映射。
void visit(override_entry& op, auto&& field) {
  field(instance_action(op) ? role::instance_target : role::target, op.target);
  auto parent = [&](auto& position) {
    if (position.parent)
      field(role::parent, *position.parent);
  };
  auto placement = [&](move_object& move) {
    parent(move);
    if (auto* anchor = std::get_if<object_address>(&move.anchor))
      field(role::anchor, *anchor);
    if (auto* anchor = std::get_if<prefab_instance_address>(&move.anchor)) {
      object_address address{anchor->instance_path, anchor->instance_id};
      if (field(role::instance_anchor, address) == role::anchor)
        move.anchor = address;
      else
        *anchor = {std::move(address.instance_path), address.object_id};
    }
  };
  if (auto* action = std::get_if<move_object>(&op.action))
    placement(*action);
  if (auto* action = std::get_if<add_object>(&op.action))
    placement(action->placement);
  if (auto* action = std::get_if<move_prefab_instance>(&op.action))
    placement(action->placement);
  if (auto* action = std::get_if<add_prefab_instance>(&op.action))
    placement(action->placement);
  if (auto* action = std::get_if<hierarchy_attachment>(&op.action))
    parent(*action);
  if (auto* link = std::get_if<bind_reference>(&op.action))
    field(role::link, link->target.object);
}
void visit_record(auto& obj, auto&& field) {
  if (obj.parent)
    field(role::parent, *obj.parent, guid{}, guid{});
  for (auto& [slot, target] : obj.links)
    field(role::link, target.object, slot, target.component_id);
}
void scan_entries(std::vector<author_reference>& refs, guid owner,
                  const std::vector<override_entry>& ops) {
  for (auto op : ops) {
    if (owner)
      detail::qualify_override(op, owner);
    visit(op, [&](role kind, object_address& address) {
      author_reference ref{owner, op.id, kind, address};
      if (kind == role::link) {
        auto& link = std::get<bind_reference>(op.action);
        ref.slot = link.slot;
        ref.component = link.target.component_id;
        ref.origin = link.origin;
      }
      refs.push_back(std::move(ref));
      return kind;
    });
  }
}
auto fail(conflict reason, guid owner, guid entry = {}) {
  return caors::unexpected{diagnostic{reason, owner, entry}};
}
using result = caors::result<instance_edit, diagnostic>;
}
void detail::qualify_override(override_entry& op, guid owner) {
  visit(op, [&](role kind, object_address& address) {
    if (kind != role::link || std::get<bind_reference>(op.action).origin == reference_origin::local)
      address.instance_path.insert(address.instance_path.begin(), owner);
    return kind;
  });
}
std::vector<author_reference> scan_author_references(const author_document& doc) {
  std::vector<author_reference> refs;
  for (auto& obj : doc.contents.objects)
    visit_record(obj, [&](role kind, const object_address& address, guid slot, guid component) {
      refs.push_back({obj.address.object_id, {}, kind, address, slot, component});
    });
  for (auto& record : doc.contents.prefab_instances) {
    if (record.placement.parent)
      refs.push_back({record.instance_id, {}, role::parent, *record.placement.parent});
    scan_entries(refs, record.instance_id, record.overrides);
  }
  scan_entries(refs, {}, doc.contents.overrides);
  return refs;
}

result duplicate_instance(const author_documents& docs, guid owner, guid instance, guid copy,
                          const reflection_generation& generation) {
  if (!docs.contains(owner))
    return fail(conflict::missing, owner, instance);
  auto& source = docs.at(owner).contents;
  auto original =
      std::ranges::find(source.prefab_instances, instance, &prefab_instance_record::instance_id);
  if (original == source.prefab_instances.end())
    return fail(conflict::missing, owner, instance);
  graph before;
  if (auto issue = detail::validate_snapshot(docs, generation, owner, nullptr, &before))
    return caors::unexpected{*issue};
  if (!copy || copy == instance ||
      std::ranges::any_of(before, [&](auto& obj) { return inside(obj.address, copy); }))
    return fail(conflict::identity, owner, copy);
  instance_edit edit{docs, {}};
  auto& graph_doc = edit.documents.at(owner).contents;
  auto duplicate = *original;
  duplicate.instance_id = copy;
  auto replace = [&](object_address& address) {
    if (inside(address, instance))
      address.instance_path.front() = copy;
  };
  for (auto& obj : before)
    if (inside(obj.address, instance)) {
      auto address = obj.address;
      replace(address);
      edit.remap.emplace(obj.address, address);
    }
  if (edit.remap.empty())
    return fail(conflict::missing, owner, instance);
  // 文档级覆盖仅复制作用于原实例的操作。外部指向原实例的引用保持不变。
  std::map<guid, guid> ids;
  auto reserve = [&](guid id) { ids.emplace(id, guid::v5(copy, id.string())); };
  for (auto& op : duplicate.overrides)
    reserve(op.id);
  for (auto& op : source.overrides)
    if (inside(op.target, instance) ||
        (instance_action(op) && op.target.instance_path.empty() && op.target.object_id == instance))
      reserve(op.id);
  auto rekey = [&](override_entry& op) {
    op.id = ids.at(op.id);
    for (auto& dep : op.dependencies)
      if (ids.contains(dep))
        dep = ids.at(dep);
  };
  for (auto& op : duplicate.overrides) {
    rekey(op);
    if (auto* link = std::get_if<bind_reference>(&op.action);
        link && link->origin == reference_origin::document)
      replace(link->target.object);
  }
  graph_doc.prefab_instances.push_back(std::move(duplicate));
  if (!ids.empty()) {
    auto order = detail::ordered_overrides(source);
    if (!order)
      return fail(conflict::dependency, owner);
    graph_doc.override_order.clear();
    for (auto entry : *order) {
      auto id = entry.op->id;
      graph_doc.override_order.push_back(id);
      if (ids.contains(id))
        graph_doc.override_order.push_back(ids.at(id));
    }
    graph_doc.overrides.clear();
    for (auto op : source.overrides) {
      graph_doc.overrides.push_back(op);
      if (!ids.contains(op.id))
        continue;
      rekey(op);
      visit(op, [&](role kind, object_address& address) {
        if ((kind == role::instance_target || kind == role::instance_anchor) &&
            address.instance_path.empty() && address.object_id == instance)
          address.object_id = copy;
        else
          replace(address);
        return kind;
      });
      graph_doc.overrides.push_back(std::move(op));
    }
  }
  graph after;
  if (auto issue = detail::validate_snapshot(edit.documents, generation, owner, nullptr, &after))
    return caors::unexpected{*issue};
  auto layout = validate(after, false);
  if (!layout)
    return fail(conflict::hierarchy, owner, instance);
  for (auto& obj : before) {
    if (!inside(obj.address, instance))
      continue;
    replace(obj.address);
    visit_record(obj, [&](role, object_address& address, guid, guid) { replace(address); });
    auto at = layout->index.find(obj.address);
    if (at == layout->index.end())
      return fail(conflict::missing, owner, instance);
    // 新增兄弟可能触发重排，比较其余对象数据与绑定。
    obj.order = after[at->second].order;
    if (obj != after[at->second])
      return fail(conflict::scope_violation, owner, instance);
  }
  return edit;
}

result unpack_instance(const author_documents& docs, guid owner, guid instance,
                       const reflection_generation& generation) {
  if (!docs.contains(owner))
    return fail(conflict::missing, owner, instance);
  auto& original = docs.at(owner);
  auto& source = original.contents;
  auto record =
      std::ranges::find(source.prefab_instances, instance, &prefab_instance_record::instance_id);
  if (record == source.prefab_instances.end())
    return fail(conflict::missing, owner, instance);
  graph before;
  if (auto issue = detail::validate_snapshot(docs, generation, owner, nullptr, &before))
    return caors::unexpected{*issue};
  prefab_library library;
  for (auto& [id, doc] : docs)
    if (doc.kind == document_kind::prefab)
      library.emplace(id, prefab_document{doc.base, doc.contents});
  std::map<std::vector<guid>, object_address> roots;
  auto expanded = detail::expand_for_unpack(record->source.id(), library, roots);
  if (!expanded)
    return caors::unexpected{expanded.error()};
  instance_edit edit{docs, {}};
  auto& dest = edit.documents.at(owner);
  auto& graph_doc = dest.contents;
  // 先分配全部本地身份，再改父边和链接。组件身份只在对象内唯一，保持不变。
  std::set<guid> used;
  for (auto& obj : before)
    used.insert(obj.address.object_id);
  for (auto& obj : source.objects)
    used.insert(obj.address.object_id);
  for (auto& op : source.overrides)
    if (std::holds_alternative<add_object>(op.action))
      used.insert(op.target.object_id);
  auto allocate = [&](const object_address& address) {
    if (edit.remap.contains(address))
      return;
    auto ns = owner;
    for (auto id : address.instance_path)
      ns = guid::v5(ns, id.string());
    auto id = guid::v5(ns, address.object_id.string());
    while (!used.insert(id).second)
      id = guid::v5(id, "unpack");
    edit.remap.emplace(address, object_address{{}, id});
  };
  // 本地对象先于实例进入图。解除同序实例时，仅在原顺序会反转的兄弟组中显式编号。
  auto placement = record->placement;
  bool tied = std::any_of(source.prefab_instances.begin(), record, [&](auto& sibling) {
    return sibling.placement.parent == placement.parent &&
           sibling.placement.order == placement.order;
  });
  if (tied) {
    std::vector<std::uint32_t*> orders;
    for (auto& obj : graph_doc.objects)
      if (obj.parent == placement.parent)
        orders.push_back(&obj.order);
    for (auto& sibling : graph_doc.prefab_instances)
      if (sibling.placement.parent == placement.parent)
        orders.push_back(sibling.instance_id == instance ? &placement.order
                                                         : &sibling.placement.order);
    std::stable_sort(orders.begin(), orders.end(), [](auto a, auto b) { return *a < *b; });
    std::uint32_t rank = 0;
    for (auto* order : orders)
      *order = rank++;
  }
  for (auto& obj : *expanded) {
    qualify(obj, instance, placement.parent, placement.order);
    allocate(obj.address);
  }
  for (auto& op : record->overrides)
    if (std::holds_alternative<add_object>(op.action))
      allocate({{instance}, op.target.object_id});
  auto remap = [&](object_address& address) {
    if (auto at = edit.remap.find(address); at != edit.remap.end())
      address = at->second;
  };
  auto rewrite = [&](object_record& obj) {
    remap(obj.address);
    visit_record(obj, [&](role, object_address& address, guid, guid) { remap(address); });
  };
  for (auto& obj : graph_doc.objects)
    rewrite(obj);
  for (auto& obj : *expanded) {
    rewrite(obj);
    graph_doc.objects.push_back(std::move(obj));
  }
  std::erase_if(graph_doc.prefab_instances,
                [&](auto& item) { return item.instance_id == instance; });
  for (auto& other : graph_doc.prefab_instances) {
    if (other.placement.parent)
      remap(*other.placement.parent);
    for (auto& op : other.overrides)
      if (auto* link = std::get_if<bind_reference>(&op.action);
          link && link->origin == reference_origin::document)
        remap(link->target.object);
  }
  auto ordered = detail::ordered_overrides(source);
  if (!ordered)
    return fail(conflict::dependency, owner);
  graph_doc.overrides.clear();
  graph_doc.override_order.clear();
  for (auto entry : *ordered) {
    graph_doc.override_order.push_back(entry.op->id);
    if (entry.owner && entry.owner != instance)
      continue;
    auto op = *entry.op;
    if (entry.owner)
      detail::qualify_override(op, entry.owner);
    bool invalid = false, convert = false;
    visit(op, [&](role kind, object_address& address) {
      if (kind == role::instance_anchor || kind == role::instance_target) {
        auto key = address.instance_path;
        key.push_back(address.object_id);
        if (key.front() != instance)
          return kind;
        key.erase(key.begin());
        auto root = roots.find(key);
        if (root == roots.end() || (kind == role::instance_target &&
                                    !std::holds_alternative<move_prefab_instance>(op.action))) {
          invalid = true;
          return kind;
        }
        address = root->second;
        address.instance_path.insert(address.instance_path.begin(), instance);
        if (kind == role::instance_target)
          convert = true;
        kind = kind == role::instance_anchor ? role::anchor : role::target;
      }
      remap(address);
      return kind;
    });
    if (invalid)
      return fail(conflict::scope_violation, owner, op.id);
    if (convert) {
      auto placement = std::get<move_prefab_instance>(op.action).placement;
      op.action = std::move(placement);
    }
    graph_doc.overrides.push_back(std::move(op));
  }
  auto captured = capture_document(dest.kind, std::move(graph_doc), generation, dest.base);
  if (!captured)
    return fail(conflict::property, owner, captured.error().entry);
  captured->schemas.insert(dest.schemas.begin(), dest.schemas.end());
  dest = std::move(*captured);
  graph after;
  if (auto issue = detail::validate_snapshot(edit.documents, generation, owner, nullptr, &after))
    return caors::unexpected{*issue};
  // 重新合成并核对内容与实际兄弟次序，拒绝有损转换。
  for (auto& obj : before)
    rewrite(obj);
  auto old_layout = validate(before, false), new_layout = validate(after, false);
  if (!old_layout || !new_layout || before.size() != after.size())
    return fail(conflict::hierarchy, owner, instance);
  for (auto& obj : before) {
    auto found = new_layout->index.find(obj.address);
    if (found == new_layout->index.end())
      return fail(conflict::missing, owner, instance);
    if (tied)
      obj.order = after[found->second].order;
    if (obj != after[found->second])
      return fail(conflict::scope_violation, owner, instance);
  }
  auto siblings = [](const graph& objects, const layout& order) {
    std::map<std::optional<object_address>, std::vector<object_address>> groups;
    for (auto i : order.ordered)
      groups[objects[i].parent].push_back(objects[i].address);
    return groups;
  };
  if (siblings(before, *old_layout) != siblings(after, *new_layout))
    return fail(conflict::hierarchy, owner, instance);
  return edit;
}
}
