// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "graph_codec.h"
#include <algorithm>
#include <set>
#include <utility>

namespace gneiss::scene {
std::optional<std::vector<detail::scoped_override>>
detail::ordered_overrides(const object_graph& doc) {
  std::vector<scoped_override> entries;
  for (auto& instance : doc.prefab_instances)
    for (auto& op : instance.overrides)
      entries.push_back({instance.instance_id, &op});
  for (auto& op : doc.overrides)
    entries.push_back({{}, &op});
  if (doc.override_order.empty())
    return entries;
  if (doc.override_order.size() != entries.size())
    return {};
  std::map<guid, std::size_t> positions;
  for (auto id : doc.override_order)
    if (!id || !positions.emplace(id, positions.size()).second)
      return {};
  std::vector<scoped_override> result(entries.size());
  std::optional<std::size_t> last;
  guid owner{};
  for (auto entry : entries) {
    auto found = positions.find(entry.op->id);
    if (found == positions.end())
      return {};
    auto i = found->second;
    if (result[i].op || (last && owner == entry.owner && i <= *last))
      return {};
    result[i] = entry;
    owner = entry.owner;
    last = i;
  }
  return result;
}
namespace {
using result = caors::result<graph, diagnostic>;
struct resolver {
  const prefab_library& library;
  replay_report* report;
  std::set<guid>* sources{};
  std::vector<guid> path{};
  std::set<guid> stack{};
  // 记录各声明作用域中实际展开的实例根，包含 Base 继承的实例。
  std::map<std::vector<guid>, object_address> roots{};
  // 索引键使用完整实例路径，根地址相对于实例保存。挂接变化不改变身份。
  std::optional<object_address> instance_root(const std::vector<guid>& key) const {
    auto root = roots.find(key);
    if (root == roots.end())
      return {};
    auto address = root->second;
    address.instance_path.insert(address.instance_path.begin(), key.begin() + path.size(),
                                 key.end());
    return address;
  }
  static bool within(const std::vector<guid>& candidate, const std::vector<guid>& prefix) {
    return candidate.size() >= prefix.size() &&
           std::equal(prefix.begin(), prefix.end(), candidate.begin());
  }
  void forget_instance(const std::vector<guid>& key) {
    auto it = roots.lower_bound(key);
    while (it != roots.end() && within(it->first, key))
      it = roots.erase(it);
  }
  std::optional<conflict> place(graph& next, const layout& current, std::size_t index,
                                const move_object& move, replay_item& item) const {
    if (move.parent && !current.index.contains(*move.parent))
      return conflict::missing;
    auto position = move.position;
    bool relative = position == sibling_position::before || position == sibling_position::after;
    if (!relative && position != sibling_position::first && position != sibling_position::last)
      return conflict::invalid_anchor;
    if (relative == std::holds_alternative<std::monostate>(move.anchor))
      return conflict::invalid_anchor;
    std::vector<std::size_t> siblings;
    for (auto i : current.ordered)
      if (next[i].parent == move.parent)
        siblings.push_back(i);
    auto old = siblings;
    std::erase(siblings, index);
    auto where = position == sibling_position::first ? siblings.begin() : siblings.end();
    if (relative) {
      object_address address;
      if (auto* obj = std::get_if<object_address>(&move.anchor))
        address = *obj;
      else {
        auto& instance = std::get<prefab_instance_address>(move.anchor);
        auto key = path;
        key.insert(key.end(), instance.instance_path.begin(), instance.instance_path.end());
        key.push_back(instance.instance_id);
        auto root = instance_root(key);
        if (!root)
          return conflict::anchor_missing;
        address = *root;
      }
      auto found = current.index.find(address);
      if (found == current.index.end())
        return conflict::anchor_missing;
      where = std::ranges::find(siblings, found->second);
      if (where == siblings.end())
        return conflict::invalid_anchor;
      if (position == sibling_position::after)
        ++where;
    }
    siblings.insert(where, index);
    if (old == siblings) {
      item.state = replay_state::already_satisfied;
      return {};
    }
    next[index].parent = move.parent;
    std::uint32_t order = 0;
    for (auto i : siblings)
      next[i].order = order++;
    return {};
  }
  // 限制包含重复展开和覆盖重放在内的总工作量。
  std::size_t remaining = 1u << 22;
  bool spend(std::size_t n) {
    if (n > remaining)
      return false;
    remaining -= n;
    return true;
  }
  // 只计入实际检查过的组件。常用字段在前面时不为整个组件表付费。
  caors::result<component_record*, conflict> lookup_component(object_record& object, guid id,
                                                              conflict missing) {
    for (auto& part : object.components) {
      if (!spend(1)) {
        return caors::unexpected{conflict::limit};
      }
      if (part.instance_id == id) {
        return &part;
      }
    }
    return caors::unexpected{missing};
  }
  result prefab(guid source, const detail::replay_observer& inspect = {}) {
    auto it = library.find(source);
    if (!source || it == library.end())
      return caors::unexpected{diagnostic{conflict::missing, source}};
    if (stack.contains(source))
      return caors::unexpected{diagnostic{conflict::cycle, source}};
    if (stack.size() >= 64 || !spend(1))
      return caors::unexpected{diagnostic{conflict::limit, source}};
    if (sources)
      sources->insert(source);
    stack.insert(source);
    auto output = expand(it->second.contents, source, it->second.base.id(), inspect);
    stack.erase(source);
    return output;
  }
  std::optional<conflict> apply_property(caors::value& data, const property_override& patch,
                                         replay_item& item) {
    if (patch.path.empty() || patch.path.size() > 64 ||
        std::ranges::any_of(patch.path, [](auto& step) {
          return std::holds_alternative<caors::index_step>(step);
        })) {
      return conflict::property;
    }
    auto apply = [&](caors::patch_action action) -> std::optional<conflict> {
      const caors::patch_operation operation{patch.path, std::move(action)};
      auto changed = caors::apply_patch(data, std::span{&operation, 1});
      if (!changed) {
        return conflict::property;
      }
      if (*changed == data) {
        item.state = replay_state::already_satisfied;
      }
      data = std::move(*changed);
      return {};
    };
    if (auto* value = std::get_if<caors::value>(&patch.action)) {
      return apply(caors::replace_value{*value});
    }
    auto current = caors::read_path(data, patch.path);
    auto* sequence = current ? current->as_sequence() : nullptr;
    if (!sequence || sequence->mode != caors::sequence_mode::identified) {
      return conflict::property;
    }
    if (!spend(sequence->elements.size())) {
      return conflict::limit;
    }
    auto id = detail::element_id(patch);
    if (!id) {
      return conflict::identity;
    }
    bool exists = std::ranges::find(sequence->elements, id, &caors::sequence_element::identity) !=
                  sequence->elements.end();
    if (auto* add = std::get_if<insert_element>(&patch.action)) {
      if (exists) {
        return conflict::identity;
      }
      if (!detail::valid_anchor(add->anchor, id)) {
        return conflict::invalid_anchor;
      }
      auto insert = caors::make_sequence_insert(*current, add->anchor, add->element);
      if (!insert) {
        return conflict::anchor_missing;
      }
      return apply(*insert);
    }
    if (auto* move = std::get_if<move_element>(&patch.action)) {
      if (!exists) {
        return conflict::missing;
      }
      if (!detail::valid_anchor(move->anchor, id)) {
        return conflict::invalid_anchor;
      }
      auto change = caors::make_sequence_move(*current, id, move->anchor);
      if (!change) {
        return conflict::anchor_missing;
      }
      return apply(*change);
    }
    if (!exists) {
      item.state = replay_state::already_satisfied;
      return {};
    }
    return apply(caors::sequence_remove{caors::identity_step{id}});
  }
  result expand(const object_graph& doc, guid source = {}, guid base = {},
                const detail::replay_observer& inspect = {}) {
    graph out;
    if (base) {
      auto inherited = prefab(base);
      if (!inherited)
        return caors::unexpected{inherited.error()};
      out = std::move(*inherited);
    }
    if (doc.objects.size() > 65536 - out.size() || !spend(doc.objects.size()))
      return caors::unexpected{diagnostic{conflict::limit, source}};
    std::set<guid> instances, operations;
    for (auto& obj : out)
      if (!obj.address.instance_path.empty())
        instances.insert(obj.address.instance_path.front());
    for (auto& obj : doc.objects) {
      if (!obj.address.instance_path.empty())
        return caors::unexpected{diagnostic{conflict::identity, source, obj.address.object_id}};
      if (!spend(obj.components.size()) || !spend(obj.links.size())) {
        return caors::unexpected{diagnostic{conflict::limit, source, obj.address.object_id}};
      }
      out.push_back(obj);
    }
    for (auto& item : doc.prefab_instances) {
      if (!item.instance_id || !instances.insert(item.instance_id).second)
        return caors::unexpected{diagnostic{conflict::identity, source, item.instance_id}};
      path.push_back(item.instance_id);
      auto child = prefab(item.source.id());
      if (child)
        for (auto& node : *child)
          if (!node.parent)
            roots[path] = node.address;
      path.pop_back();
      if (!child)
        return caors::unexpected{child.error()};
      if (child->size() > 65536 - out.size() || !spend(child->size()))
        return caors::unexpected{diagnostic{conflict::limit, source, item.instance_id}};
      // 先合成全部兄弟，再验证父边，允许前向挂接。外层覆盖在加前缀之后执行。
      for (auto& obj : *child) {
        qualify(obj, item.instance_id, item.placement.parent, item.placement.order);
        out.push_back(std::move(obj));
      }
    }
    auto layout = validate(out, false);
    if (!layout)
      return caors::unexpected{diagnostic{conflict::hierarchy, source}};
    // 组件增删不改变对象索引。层级变更则在候选图通过验证后统一替换。
    std::size_t component_count = 0;
    std::size_t link_count = 0;
    auto recount = [&] {
      component_count = 0;
      link_count = 0;
      for (const auto& node : out) {
        component_count += node.components.size();
        link_count += node.links.size();
      }
    };
    recount();
    // 候选图复制会遍历组件和链接，不能只按对象个数扣费。
    auto spend_copy = [&] {
      return spend(out.size()) && spend(component_count) && spend(link_count);
    };
    auto commit_structure = [&](graph& next) -> std::optional<conflict> {
      auto checked = validate(next, false);
      if (!checked || next.empty())
        return conflict::hierarchy;
      if (source && checked->roots.size() != 1)
        return conflict::root_constraint;
      if (inspect.retire && next.size() < out.size()) {
        for (const auto& node : out) {
          if (!checked->index.contains(node.address)) {
            inspect.retire(node.address);
          }
        }
      }
      const bool changed_size = next.size() != out.size();
      out.swap(next);
      if (changed_size) {
        recount();
      }
      layout = std::move(checked);
      return {};
    };
    std::set<guid> duplicates, succeeded;
    if (!spend(doc.overrides.size()))
      return caors::unexpected{diagnostic{conflict::limit, source}};
    for (auto& instance : doc.prefab_instances)
      if (!spend(instance.overrides.size()))
        return caors::unexpected{diagnostic{conflict::limit, source}};
    auto ordered = detail::ordered_overrides(doc);
    if (!ordered)
      return caors::unexpected{diagnostic{conflict::dependency, source}};
    for (auto entry : *ordered)
      if (!operations.insert(entry.op->id).second)
        duplicates.insert(entry.op->id);
    std::optional<diagnostic> first;
    for (auto [owner, original] : *ordered) {
      if (inspect.record && duplicates.contains(original->id)) {
        return caors::unexpected{diagnostic{conflict::identity, source, original->id}};
      }
      if (!spend(original->dependencies.size()))
        return caors::unexpected{diagnostic{conflict::limit, source, original->id}};
      // 只展开当前操作的地址。跨实例目标由外层对象图指定。
      std::optional<override_entry> qualified;
      if (owner) {
        qualified = *original;
        detail::qualify_override(*qualified, owner);
      }
      const auto& op = qualified ? *qualified : *original;
      replay_item item{source, op.id, replay_state::applied};
      auto apply = [&]() -> std::optional<conflict> {
        if (!op.id || duplicates.contains(op.id))
          return conflict::identity;
        for (auto dep : op.dependencies)
          if (!succeeded.contains(dep)) {
            item.state = replay_state::dependency_failed;
            item.dependency = dep;
            return {};
          }
        if (std::holds_alternative<add_prefab_instance>(op.action) ||
            std::holds_alternative<move_prefab_instance>(op.action) ||
            std::holds_alternative<remove_prefab_instance>(op.action)) {
          auto scope = op.target.instance_path;
          scope.push_back(op.target.object_id);
          if (!op.target.object_id || scope.size() > 64)
            return conflict::identity;
          auto key = path;
          key.insert(key.end(), scope.begin(), scope.end());
          if (auto* add = std::get_if<add_prefab_instance>(&op.action)) {
            if (!original->target.instance_path.empty())
              return conflict::scope_violation;
            if (!spend_copy()) {
              return conflict::limit;
            }
            if (roots.contains(key) || std::ranges::any_of(out, [&](auto& node) {
                  return within(node.address.instance_path, scope);
                }))
              return conflict::identity;
            auto parent_path = std::exchange(path, key);
            auto child = prefab(add->source.id());
            path = std::move(parent_path);
            // 失败时移除递归展开留下的子实例索引，让后续独立操作看到原图。
            auto insert = [&]() -> std::optional<conflict> {
              if (!child)
                return child.error().reason;
              if (child->size() > 65536 - out.size() || !spend(child->size()))
                return conflict::limit;
              auto next = out;
              std::size_t index = next.size();
              for (auto& node : *child) {
                if (!node.parent) {
                  roots[key] = node.address;
                  index = next.size();
                }
                for (auto i = scope.rbegin(); i != scope.rend(); ++i)
                  qualify(node, *i, {}, 0);
                next.push_back(std::move(node));
              }
              if (auto issue = place(next, *layout, index, add->placement, item))
                return issue;
              return commit_structure(next);
            };
            auto issue = insert();
            if (issue)
              forget_instance(key);
            return issue;
          }
          auto root = instance_root(key);
          if (!root || !layout->index.contains(*root))
            return conflict::missing;
          if (!spend_copy()) {
            return conflict::limit;
          }
          auto next = out;
          if (auto* move = std::get_if<move_prefab_instance>(&op.action)) {
            if (auto issue = place(next, *layout, layout->index.at(*root), move->placement, item))
              return issue;
            return commit_structure(next);
          }
          // 实例成员即使已重挂也随实例删除。外部子节点和引用须先显式处理。
          std::erase_if(next,
                        [&](auto& node) { return within(node.address.instance_path, scope); });
          for (auto& node : next) {
            if (node.parent && within(node.parent->instance_path, scope))
              return conflict::scope_violation;
            for (auto& link : node.links)
              if (within(link.second.object.instance_path, scope))
                return conflict::reference;
          }
          if (auto issue = commit_structure(next))
            return issue;
          forget_instance(key);
          return {};
        }
        auto pos = layout->index.find(op.target);
        if (auto* add = std::get_if<add_object>(&op.action)) {
          if (!original->target.instance_path.empty())
            return conflict::scope_violation;
          if (!op.target.object_id || pos != layout->index.end())
            return conflict::identity;
          if (out.size() >= 65536 || !spend_copy())
            return conflict::limit;
          auto next = out;
          next.push_back({op.target, {}, 0, add->name, add->enabled, {}});
          if (auto issue = place(next, *layout, out.size(), add->placement, item))
            return issue;
          return commit_structure(next);
        }
        if (pos == layout->index.end())
          return conflict::missing;
        auto& obj = out[pos->second];
        if (auto* add = std::get_if<add_component>(&op.action)) {
          auto& part = add->component;
          if (!part.instance_id || !part.type)
            return conflict::identity;
          if (component_count >= detail::component_limit || !spend(obj.components.size()))
            return conflict::limit;
          for (auto& existing : obj.components) {
            if (existing.instance_id == part.instance_id)
              return conflict::identity;
            if (existing.type == part.type)
              return conflict::component_duplicate;
          }
          obj.components.push_back(part);
          ++component_count;
          return {};
        }
        if (auto* remove = std::get_if<remove_component>(&op.action)) {
          if (!spend(obj.components.size() + out.size()))
            return conflict::limit;
          auto part = std::ranges::find(obj.components, remove->instance_id,
                                        &component_record::instance_id);
          if (part == obj.components.end())
            return conflict::missing;
          for (auto& node : out) {
            if (!spend(node.links.size()))
              return conflict::limit;
            for (auto& link : node.links)
              if (link.second.object == op.target &&
                  link.second.component_id == remove->instance_id)
                return conflict::reference;
          }
          obj.components.erase(part);
          --component_count;
          return {};
        }
        if (auto* patch = std::get_if<property_override>(&op.action)) {
          auto part = lookup_component(obj, patch->component, conflict::missing);
          if (!part) {
            return part.error();
          }
          if (patch->type && patch->type != (*part)->type)
            return conflict::missing;
          return apply_property((*part)->data, *patch, item);
        } else if (auto* link = std::get_if<bind_reference>(&op.action)) {
          if ((link->origin != reference_origin::local &&
               link->origin != reference_origin::document) ||
              !link->slot || !layout->index.contains(link->target.object))
            return conflict::reference;
          if (link->target.component_id) {
            auto& target = out[layout->index.at(link->target.object)];
            auto part = lookup_component(target, link->target.component_id, conflict::reference);
            if (!part) {
              return part.error();
            }
          }
          if (obj.links.contains(link->slot) && obj.links.at(link->slot) == link->target)
            item.state = replay_state::already_satisfied;
          if (obj.links.insert_or_assign(link->slot, link->target).second) {
            ++link_count;
          }
        } else {
          const auto* move = std::get_if<hierarchy_attachment>(&op.action);
          if (move && obj.parent == move->parent && obj.order == move->order) {
            if (source && layout->roots.size() != 1) {
              return conflict::root_constraint;
            }
            item.state = replay_state::already_satisfied;
            return {};
          }
          if (!spend_copy())
            return conflict::limit;
          auto next = out;
          if (auto* placement = std::get_if<move_object>(&op.action)) {
            if (auto issue = place(next, *layout, pos->second, *placement, item))
              return issue;
          } else if (move) {
            next[pos->second].parent = move->parent;
            next[pos->second].order = move->order;
          } else {
            std::set<object_address> removed{op.target};
            for (auto i = layout->ordered.rbegin(); i != layout->ordered.rend(); ++i) {
              auto& candidate = out[*i];
              if (candidate.parent && removed.contains(*candidate.parent))
                removed.insert(candidate.address);
            }
            std::erase_if(next, [&](auto& node) { return removed.contains(node.address); });
            for (auto& node : next)
              for (auto& link_entry : node.links)
                if (removed.contains(link_entry.second.object))
                  return conflict::reference;
            // 层级和实例作用域可以不同。根被删除时，不能留下已移出子树的实例成员。
            std::set<std::vector<guid>> retired;
            for (auto it = roots.lower_bound(path); it != roots.end() && within(it->first, path);
                 ++it) {
              if (removed.contains(*instance_root(it->first))) {
                retired.insert(it->first);
              }
            }
            if (!retired.empty()) {
              for (auto& node : next) {
                auto key = path;
                for (auto id : node.address.instance_path) {
                  key.push_back(id);
                  if (retired.contains(key)) {
                    return conflict::scope_violation;
                  }
                }
              }
              if (auto issue = commit_structure(next)) {
                return issue;
              }
              for (auto& key : retired) {
                roots.erase(key);
              }
              return {};
            }
          }
          return commit_structure(next);
        }
        return {};
      };
      item.reason = apply();
      if (item.reason) {
        item.state = replay_state::conflict;
        if (*item.reason == conflict::limit)
          return caors::unexpected{diagnostic{conflict::limit, source, op.id}};
      }
      if (item.reason || item.state == replay_state::dependency_failed) {
        if (!first)
          first = diagnostic{item.reason.value_or(conflict::dependency), source, op.id};
      } else
        succeeded.insert(op.id);
      // 仅当前层交付已规范化的操作。来源层可复用同一操作 ID，不参与当前层索引。
      if (inspect.record) {
        inspect.record(op, item.state);
      }
      if (report) {
        if (auto* patch = std::get_if<property_override>(&op.action);
            patch && (item.reason || item.state == replay_state::dependency_failed)) {
          item.failed_path = patch->path;
        }
        item.instance_path = path;
        if (owner)
          item.instance_path.push_back(owner);
        report->push_back(std::move(item));
      }
    }
    if (first && !inspect.record)
      return caors::unexpected{*first};
    if (out.empty() || (source && layout->roots.size() != 1))
      return caors::unexpected{diagnostic{conflict::hierarchy, source}};
    if (!resolved_links(out))
      return caors::unexpected{diagnostic{conflict::reference, source}};
    return out;
  }
};
}
caors::result<graph, diagnostic>
detail::expand_for_unpack(guid source, const prefab_library& library,
                          std::map<std::vector<guid>, object_address>& roots) {
  resolver current{library, nullptr};
  auto nodes = current.prefab(source);
  if (nodes) {
    for (auto& [key, root] : current.roots)
      roots.emplace(key, *current.instance_root(key));
    for (auto& node : *nodes)
      if (!node.parent)
        roots[{}] = node.address;
  }
  return nodes;
}
caors::result<graph, diagnostic> detail::inspect_graph(const author_document& doc, guid owner,
                                                       const prefab_library& library,
                                                       replay_report& report,
                                                       const replay_observer& inspect) {
  resolver current{library, &report};
  if (doc.kind == document_kind::prefab)
    return current.prefab(owner, inspect);
  return current.expand(doc.contents, {}, {}, inspect);
}
caors::result<scene_asset, diagnostic> resolve_scene(const object_graph& input,
                                                     const prefab_library& library,
                                                     replay_report* report,
                                                     std::set<guid>* sources) {
  if (report)
    report->clear();
  if (sources)
    sources->clear();
  auto graph_result = resolver{library, report, sources}.expand(input);
  if (!graph_result)
    return caors::unexpected{graph_result.error()};
  return scene_asset{std::move(*graph_result)};
}
caors::result<prefab_asset, diagnostic> resolve_prefab(asset::ref<prefab_asset> source,
                                                       const prefab_library& library,
                                                       replay_report* report,
                                                       std::set<guid>* sources) {
  if (report)
    report->clear();
  if (sources)
    sources->clear();
  auto graph_result = resolver{library, report, sources}.prefab(source.id());
  if (!graph_result)
    return caors::unexpected{graph_result.error()};
  return prefab_asset{std::move(*graph_result)};
}
}
