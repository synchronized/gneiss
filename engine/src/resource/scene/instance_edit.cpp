// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "graph_codec.h"
#include <algorithm>
#include <iterator>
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

namespace {
using addresses = std::map<object_address, object_address>;
struct changes {
  addresses objects;
  // 实例改变所属作用域时保留实例身份。解除实例时，锚点和移动改指实际根对象。
  addresses instances, unpacked;
};
object_address prefixed(object_address value, const std::vector<guid>& path) {
  value.instance_path.insert(value.instance_path.begin(), path.begin(), path.end());
  return value;
}
void translate(object_address& value, const addresses& map) {
  if (auto found = map.find(value); found != map.end())
    value = found->second;
}
bool rewrite_operation(override_entry& op, guid scope, const changes& map) {
  bool convert = false, valid = true;
  visit(op, [&](role kind, object_address& address) {
    bool local = scope && (kind != role::link ||
                           std::get<bind_reference>(op.action).origin == reference_origin::local);
    if (local)
      address.instance_path.insert(address.instance_path.begin(), scope);
    if (kind == role::instance_anchor || kind == role::instance_target) {
      auto root = map.unpacked.find(address);
      if (root != map.unpacked.end()) {
        if (kind == role::instance_target) {
          convert = std::holds_alternative<move_prefab_instance>(op.action);
          if (!convert)
            valid = false;
        }
        address = root->second;
        kind = kind == role::instance_anchor ? role::anchor : role::target;
      } else
        translate(address, map.instances);
    } else
      translate(address, map.objects);
    if (local) {
      if (!inside(address, scope))
        valid = false;
      else
        address.instance_path.erase(address.instance_path.begin());
    }
    return kind;
  });
  if (convert) {
    auto placement = std::get<move_prefab_instance>(op.action).placement;
    op.action = std::move(placement);
  }
  return valid;
}
std::optional<diagnostic> rewrite_document(object_graph& doc, guid id, const changes& map) {
  for (auto& obj : doc.objects)
    visit_record(
        obj, [&](role, object_address& address, guid, guid) { translate(address, map.objects); });
  for (auto& item : doc.prefab_instances) {
    if (item.placement.parent)
      translate(*item.placement.parent, map.objects);
    for (auto& op : item.overrides)
      if (!rewrite_operation(op, item.instance_id, map))
        return diagnostic{conflict::scope_violation, id, op.id};
  }
  for (auto& op : doc.overrides)
    if (!rewrite_operation(op, {}, map))
      return diagnostic{conflict::scope_violation, id, op.id};
  return {};
}
// 沿编辑前的依赖关系传播。每个放置点独立加前缀，Variant 的 Base 边不增加层级。
std::optional<diagnostic> propagate(const author_documents& docs, instance_edit& edit, guid owner,
                                    const changes& initial) {
  struct edge {
    guid consumer;
    std::vector<guid> path;
  };
  std::map<guid, std::vector<edge>> uses;
  for (auto& [id, doc] : docs) {
    if (!doc.base.empty())
      uses[doc.base.id()].push_back({id, {}});
    for (auto& item : doc.contents.prefab_instances)
      uses[item.source.id()].push_back({id, {item.instance_id}});
    auto ordered = detail::ordered_overrides(doc.contents);
    if (!ordered)
      return diagnostic{conflict::dependency, id};
    for (auto [scope, op] : *ordered)
      if (auto* add = std::get_if<add_prefab_instance>(&op->action)) {
        std::vector<guid> path;
        if (scope)
          path.push_back(scope);
        path.push_back(op->target.object_id);
        uses[add->source.id()].push_back({id, std::move(path)});
      }
  }
  std::map<guid, changes> affected;
  std::vector<edge> pending{{owner, {}}};
  while (!pending.empty()) {
    auto current = std::move(pending.back());
    pending.pop_back();
    for (auto placement : uses[current.consumer]) {
      placement.path.insert(placement.path.end(), current.path.begin(), current.path.end());
      auto& map = affected[placement.consumer];
      // 单个文档可能反复增删来源，传播量也遵守合成工作量上限。
      if (placement.path.size() > 64 || map.objects.size() + initial.objects.size() > (1u << 22))
        return diagnostic{conflict::limit, placement.consumer};
      auto append = [&](const addresses& src, addresses& dest) {
        for (auto& [a, b] : src)
          if (!dest.emplace(prefixed(a, placement.path), prefixed(b, placement.path)).second)
            return false;
        return true;
      };
      if (!append(initial.objects, map.objects) || !append(initial.instances, map.instances) ||
          !append(initial.unpacked, map.unpacked))
        return diagnostic{conflict::identity, placement.consumer};
      pending.push_back(std::move(placement));
    }
  }
  for (auto& [id, map] : affected) {
    if (auto error = rewrite_document(edit.documents.at(id).contents, id, map))
      return error;
    edit.dependent_remaps.emplace(id, std::move(map.objects));
  }
  return {};
}
// 重排覆盖的持有者，不改变操作间的重放顺序。
bool lift_operations(object_graph& dest, const object_graph& source, const std::set<guid>& lifted) {
  auto ordered = detail::ordered_overrides(source);
  if (!ordered)
    return false;
  dest.overrides.clear();
  dest.override_order.clear();
  for (auto [scope, entry] : *ordered) {
    dest.override_order.push_back(entry->id);
    if (scope && !lifted.contains(scope))
      continue;
    dest.overrides.push_back(*entry);
    if (scope)
      detail::qualify_override(dest.overrides.back(), scope);
  }
  return true;
}
bool equivalent(graph before, const graph& after, const addresses& map) {
  if (before.size() != after.size())
    return false;
  for (auto& obj : before) {
    translate(obj.address, map);
    visit_record(obj, [&](role, object_address& address, guid, guid) { translate(address, map); });
  }
  auto old_layout = validate(before, false), new_layout = validate(after, false);
  if (!old_layout || !new_layout)
    return false;
  auto siblings = [](const graph& objects, const layout& order) {
    std::map<std::optional<object_address>, std::vector<object_address>> groups;
    for (auto i : order.ordered)
      groups[objects[i].parent].push_back(objects[i].address);
    return groups;
  };
  if (siblings(before, *old_layout) != siblings(after, *new_layout))
    return false;
  for (auto& obj : before) {
    auto found = new_layout->index.find(obj.address);
    if (found == new_layout->index.end())
      return false;
    obj.order = after[found->second].order;
    if (obj != after[found->second])
      return false;
  }
  return true;
}
result finish(const author_documents& docs, instance_edit edit, guid owner, changes map,
              graph before, const reflection_generation& generation) {
  if (auto error = propagate(docs, edit, owner, map))
    return caors::unexpected{*error};
  edit.remap = std::move(map.objects);
  // 在每个使用点比较编辑前后的实际对象、链接与兄弟顺序。只通过合成不足以排除错绑。
  prefab_library library;
  if (!edit.dependent_remaps.empty())
    for (auto& [id, doc] : docs)
      if (doc.kind == document_kind::prefab)
        library.emplace(id, prefab_document{doc.base, doc.contents});
  auto verify = [&](guid id, const graph& after) {
    if (id == owner)
      return equivalent(std::move(before), after, edit.remap);
    auto found = edit.dependent_remaps.find(id);
    if (found == edit.dependent_remaps.end())
      return true;
    auto& doc = docs.at(id);
    if (doc.kind == document_kind::scene) {
      auto old = resolve_scene(doc.contents, library);
      return old && equivalent(std::move(old->objects), after, found->second);
    }
    auto old = resolve_prefab(asset::ref<prefab_asset>{id}, library);
    return old && equivalent(std::move(old->objects), after, found->second);
  };
  if (auto issue =
          detail::validate_snapshot(edit.documents, generation, owner, nullptr, nullptr, verify))
    return caors::unexpected{*issue};
  return edit;
}
}
result unpack_instance(const author_documents& docs, guid owner, guid instance,
                       const reflection_generation& generation, unpack_mode mode) {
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
  changes map;
  auto allocate = [&](const object_address& address) {
    if (map.objects.contains(address))
      return;
    auto ns = owner;
    for (auto id : address.instance_path)
      ns = guid::v5(ns, id.string());
    auto id = guid::v5(ns, address.object_id.string());
    while (!used.insert(id).second)
      id = guid::v5(id, "unpack");
    map.objects.emplace(address, object_address{{}, id});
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

  auto& object_map = map.objects;
  std::erase_if(graph_doc.prefab_instances,
                [&](auto& item) { return item.instance_id == instance; });
  if (!lift_operations(graph_doc, source, {instance}))
    return fail(conflict::dependency, owner);
  const bool keep = mode == unpack_mode::keep_nested;
  if (!keep && mode != unpack_mode::recursive)
    return fail(conflict::scope_violation, owner);
  std::map<guid, guid> promoted;
  std::vector<override_entry> imported;
  std::vector<guid> replay;
  if (keep) {
    // Base 到 Variant 逐层导入声明，嵌套实例仍引用原资产，不烘焙其内容。
    std::vector<guid> layers;
    for (auto id = record->source.id(); id; id = docs.at(id).base.id())
      layers.push_back(id);
    for (auto it = layers.rbegin(); it != layers.rend(); ++it) {
      auto& layer = docs.at(*it).contents;
      auto ns = guid::v5(instance, it->string());
      std::map<guid, guid> ids;
      auto ordered = detail::ordered_overrides(layer);
      if (!ordered)
        return fail(conflict::dependency, *it);
      for (auto entry : *ordered) {
        auto id = guid::v5(ns, entry.op->id.string());
        ids.emplace(entry.op->id, id);
        replay.push_back(id);
      }
      auto rekey = [&](override_entry& op) {
        op.id = ids.at(op.id);
        for (auto& dep : op.dependencies)
          dep = ids.at(dep);
        if (auto* link = std::get_if<bind_reference>(&op.action);
            link && link->origin == reference_origin::document)
          link->target.object = prefixed(link->target.object, {instance});
      };
      for (auto obj : layer.objects) {
        qualify(obj, instance, placement.parent, placement.order);
        allocate(obj.address);
        graph_doc.objects.push_back(std::move(obj));
      }
      for (auto item : layer.prefab_instances) {
        auto next = guid::v5(ns, "instance/" + item.instance_id.string());
        promoted.emplace(item.instance_id, next);
        item.instance_id = next;
        if (item.placement.parent)
          item.placement.parent = prefixed(*item.placement.parent, {instance});
        else
          item.placement = placement;
        for (auto& op : item.overrides)
          rekey(op);
        graph_doc.prefab_instances.push_back(std::move(item));
      }
      for (auto op : layer.overrides) {
        rekey(op);
        if (std::holds_alternative<add_prefab_instance>(op.action)) {
          auto id = op.target.object_id;
          promoted.try_emplace(id, guid::v5(ns, "instance/" + id.string()));
        }
        detail::qualify_override(op, instance);
        if (std::holds_alternative<add_object>(op.action))
          allocate(op.target);
        imported.push_back(std::move(op));
      }
    }
    graph_doc.overrides.insert(graph_doc.overrides.begin(), imported.begin(), imported.end());
    graph_doc.override_order.insert(graph_doc.override_order.begin(), replay.begin(), replay.end());
  }
  for (auto& obj : *expanded) {
    qualify(obj, instance, placement.parent, placement.order);
    if (keep && obj.address.instance_path.size() > 1) {
      auto address = obj.address;
      address.instance_path.erase(address.instance_path.begin());
      auto found = promoted.find(address.instance_path.front());
      if (found == promoted.end())
        return fail(conflict::scope_violation, owner, instance);
      address.instance_path.front() = found->second;
      object_map.emplace(obj.address, std::move(address));
    } else
      allocate(obj.address);
    if (!keep)
      graph_doc.objects.push_back(std::move(obj));
  }
  // 放置点自身新增的实例不在来源展开图中。解除后仍由原操作创建，不能烘焙进本地对象。
  for (auto& op : record->overrides) {
    if (std::holds_alternative<add_object>(op.action)) {
      allocate({{instance}, op.target.object_id});
    } else if (std::holds_alternative<add_prefab_instance>(op.action)) {
      auto id = op.target.object_id;
      auto next = guid::v5(instance, "instance/" + id.string());
      map.instances.emplace(object_address{{instance}, id}, object_address{{}, next});
    }
  }
  for (auto& obj : before) {
    auto& address = obj.address;
    if (!inside(address, instance) || address.instance_path.size() < 2) {
      continue;
    }
    auto added = map.instances.find({{instance}, address.instance_path[1]});
    if (added == map.instances.end()) {
      continue;
    }
    auto mapped = address;
    auto& path = mapped.instance_path;
    path.erase(path.begin());
    path.front() = added->second.object_id;
    map.objects.emplace(address, mapped);
    while (path.size() > 1) {
      object_address from{
          {address.instance_path.begin(), address.instance_path.begin() + std::ssize(path)},
          path.back()};
      object_address to{{path.begin(), path.end() - 1}, path.back()};
      if (!map.instances.emplace(from, to).second) {
        break;
      }
      path.pop_back();
    }
  }
  for (auto& [key, root] : roots) {
    auto path = key;
    path.insert(path.begin(), instance);
    object_address old{{path.begin(), path.end() - 1}, path.back()};
    if (keep && !key.empty()) {
      if (!promoted.contains(key.front()))
        return fail(conflict::scope_violation, owner, instance);
      path.erase(path.begin());
      path.front() = promoted.at(key.front());
      map.instances.emplace(old, object_address{{path.begin(), path.end() - 1}, path.back()});
    } else {
      auto mapped = prefixed(root, {instance});
      translate(mapped, object_map);
      map.unpacked.emplace(old, mapped);
    }
  }
  for (auto& obj : graph_doc.objects)
    translate(obj.address, object_map);
  if (auto issue = rewrite_document(graph_doc, owner, map))
    return caors::unexpected{*issue};
  auto captured = capture_document(dest.kind, std::move(graph_doc), generation, dest.base);
  if (!captured)
    return fail(conflict::property, owner, captured.error().entry);
  captured->schemas.insert(dest.schemas.begin(), dest.schemas.end());
  dest = std::move(*captured);
  return finish(docs, std::move(edit), owner, std::move(map), std::move(before), generation);
}

result extract_prefab(const author_documents& docs, guid owner, guid root, guid asset_id,
                      guid instance, const reflection_generation& generation) {
  if (!docs.contains(owner))
    return fail(conflict::missing, owner, root);
  if (!asset_id || !instance || docs.contains(asset_id))
    return fail(conflict::identity, owner, instance);
  auto& doc = docs.at(owner);
  auto& source = doc.contents;
  auto selected =
      std::ranges::find(source.objects, object_address{{}, root}, &object_record::address);
  if (selected == source.objects.end())
    return fail(conflict::missing, owner, root);
  graph before;
  if (auto issue = detail::validate_snapshot(docs, generation, owner, nullptr, &before))
    return caors::unexpected{*issue};
  if (std::ranges::any_of(before, [&](auto& node) { return inside(node.address, instance); }) ||
      std::ranges::find(source.prefab_instances, instance, &prefab_instance_record::instance_id) !=
          source.prefab_instances.end())
    return fail(conflict::identity, owner, instance);
  // 按实际层级选择子树。嵌套实例不可部分拆开，需先显式解除。
  auto order = validate(before, false);
  if (!order || !order->index.contains(selected->address))
    return fail(conflict::missing, owner, root);
  changes map;
  std::set<guid> included;
  for (auto i = order->ordered.rbegin(); i != order->ordered.rend(); ++i) {
    auto& obj = before[*i];
    if (obj.address == selected->address || (obj.parent && map.objects.contains(*obj.parent))) {
      map.objects.emplace(obj.address, prefixed(obj.address, {instance}));
      if (!obj.address.instance_path.empty())
        included.insert(obj.address.instance_path.front());
    }
  }
  for (auto& node : before)
    if (!node.address.instance_path.empty() &&
        included.contains(node.address.instance_path.front()) &&
        !map.objects.contains(node.address))
      return fail(conflict::scope_violation, owner, node.address.object_id);
  instance_edit edit{docs, {}};
  auto& dest = edit.documents.at(owner).contents;
  object_graph extracted;
  std::vector<override_entry> external;
  // 模板不能直接依赖场景对象。将向外的槽绑定留在原文档，先于原有覆盖重放。
  for (auto obj : source.objects) {
    if (!map.objects.contains(obj.address))
      continue;
    if (obj.address == selected->address) {
      obj.parent.reset();
      obj.order = 0;
    }
    for (auto it = obj.links.begin(); it != obj.links.end();) {
      if (map.objects.contains(it->second.object)) {
        ++it;
        continue;
      }
      auto id = guid::v5(instance, obj.address.object_id.string() + "/" + it->first.string());
      external.push_back(
          {id, obj.address, bind_reference{it->first, it->second, reference_origin::document}});
      it = obj.links.erase(it);
    }
    extracted.objects.push_back(std::move(obj));
  }
  for (auto item : source.prefab_instances) {
    if (!included.contains(item.instance_id))
      continue;
    item.overrides.clear();
    extracted.prefab_instances.push_back(std::move(item));
  }
  for (auto& [address, mapped] : map.objects) {
    auto path = address.instance_path;
    while (!path.empty()) {
      object_address at{{path.begin(), path.end() - 1}, path.back()};
      if (!map.instances.emplace(at, prefixed(at, {instance})).second)
        break;
      path.pop_back();
    }
  }
  auto created = capture_document(document_kind::prefab, std::move(extracted), generation);
  if (!created)
    return fail(conflict::property, asset_id, created.error().entry);
  edit.documents.emplace(asset_id, std::move(*created));
  hierarchy_attachment where{selected->parent, selected->order};
  // 替换后根从本地对象表移动到实例表，避免同序的本地兄弟越过它。
  std::vector<std::uint32_t*> siblings;
  for (auto& obj : dest.objects)
    if (obj.parent == where.parent)
      siblings.push_back(obj.address == selected->address ? &where.order : &obj.order);
  for (auto& item : dest.prefab_instances)
    if (item.placement.parent == where.parent)
      siblings.push_back(&item.placement.order);
  if (std::count_if(siblings.begin(), siblings.end(),
                    [&](auto* value) { return *value == where.order; }) > 1) {
    std::stable_sort(siblings.begin(), siblings.end(), [](auto a, auto b) { return *a < *b; });
    std::uint32_t rank = 0;
    for (auto* value : siblings)
      *value = rank++;
  }
  std::erase_if(dest.objects, [&](auto& obj) { return map.objects.contains(obj.address); });
  std::erase_if(dest.prefab_instances,
                [&](auto& item) { return included.contains(item.instance_id); });
  dest.prefab_instances.push_back({instance, asset::ref<prefab_asset>{asset_id}, where});
  if (!lift_operations(dest, source, included))
    return fail(conflict::dependency, owner);
  std::vector<guid> bindings;
  for (auto& op : external)
    bindings.push_back(op.id);
  dest.override_order.insert(dest.override_order.begin(), bindings.begin(), bindings.end());
  dest.overrides.insert(dest.overrides.begin(), external.begin(), external.end());
  if (auto issue = rewrite_document(dest, owner, map))
    return caors::unexpected{*issue};
  // 新增操作只能在目标所在作用域声明。保留文档回放顺序和依赖，仅迁移操作的存放位置。
  auto& replacement = dest.prefab_instances.back();
  auto relocate = [&](const override_entry& op) {
    return inside(op.target, instance) && (std::holds_alternative<add_object>(op.action) ||
                                           std::holds_alternative<add_prefab_instance>(op.action));
  };
  for (auto& op : dest.overrides) {
    if (!relocate(op)) {
      continue;
    }
    auto local = op;
    bool valid = local.target.instance_path.size() == 1;
    visit(local, [&](role kind, object_address& address) {
      if (inside(address, instance)) {
        address.instance_path.erase(address.instance_path.begin());
      } else {
        valid = false;
      }
      return kind;
    });
    if (!valid) {
      return fail(conflict::scope_violation, owner, op.id);
    }
    replacement.overrides.push_back(std::move(local));
  }
  std::erase_if(dest.overrides, relocate);
  return finish(docs, std::move(edit), owner, std::move(map), std::move(before), generation);
}
}
