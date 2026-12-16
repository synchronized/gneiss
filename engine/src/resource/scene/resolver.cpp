// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include <algorithm>
#include <gneiss/resource/scene/resolver.h>
#include <set>

namespace gneiss::scene {
namespace {
using result = caors::result<graph, diagnostic>;
struct resolver {
  const prefab_library& library;
  replay_report* report;
  std::vector<guid> path{};
  std::set<guid> stack{};
  // 限制包含重复展开和覆盖重放在内的总工作量。
  std::size_t remaining = 1u << 22;
  bool spend(std::size_t n) {
    if (n > remaining)
      return false;
    remaining -= n;
    return true;
  }
  result prefab(guid source) {
    auto it = library.find(source);
    if (!source || it == library.end())
      return caors::unexpected{diagnostic{conflict::missing, source}};
    if (stack.contains(source))
      return caors::unexpected{diagnostic{conflict::cycle, source}};
    if (stack.size() >= 64 || !spend(1))
      return caors::unexpected{diagnostic{conflict::limit, source}};
    stack.insert(source);
    auto output = expand(it->second.contents, source, it->second.base.id());
    stack.erase(source);
    return output;
  }
  result expand(const document& doc, guid source = {}, guid base = {}) {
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
      out.push_back(obj);
    }
    for (auto& item : doc.instances) {
      if (!item.instance_id || !instances.insert(item.instance_id).second)
        return caors::unexpected{diagnostic{conflict::identity, source, item.instance_id}};
      path.push_back(item.instance_id);
      auto child = prefab(item.source.id());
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
    std::set<guid> duplicates, succeeded;
    for (auto& op : doc.overrides)
      if (!operations.insert(op.id).second)
        duplicates.insert(op.id);
    std::optional<diagnostic> first;
    for (auto& op : doc.overrides) {
      if (!spend(1 + op.dependencies.size()))
        return caors::unexpected{diagnostic{conflict::limit, source, op.id}};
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
        auto pos = layout->index.find(op.target);
        if (pos == layout->index.end())
          return conflict::missing;
        auto& obj = out[pos->second];
        if (auto* patch = std::get_if<property_override>(&op.action)) {
          auto part =
              std::ranges::find(obj.components, patch->component, &component_record::instance_id);
          if (part == obj.components.end() || (patch->type && patch->type != part->type))
            return conflict::missing;
          if (patch->path.empty() || std::ranges::any_of(patch->path, [](auto& step) {
                return std::holds_alternative<caors::index_step>(step);
              }))
            return conflict::property;
          const caors::patch_operation replace{patch->path,
                                               caors::replace_value{patch->replacement}};
          auto changed = caors::apply_patch(part->data, std::span{&replace, 1});
          if (!changed)
            return conflict::property;
          if (*changed == part->data)
            item.state = replay_state::already_satisfied;
          part->data = std::move(*changed);
        } else if (auto* link = std::get_if<bind_reference>(&op.action)) {
          if (!link->slot || !layout->index.contains(link->target.object))
            return conflict::reference;
          auto& parts = out[layout->index.at(link->target.object)].components;
          if (link->target.component_id &&
              std::ranges::find(parts, link->target.component_id, &component_record::instance_id) ==
                  parts.end())
            return conflict::reference;
          if (obj.links.contains(link->slot) && obj.links.at(link->slot) == link->target)
            item.state = replay_state::already_satisfied;
          obj.links[link->slot] = link->target;
        } else {
          if (!spend(out.size()))
            return conflict::limit;
          auto next = out;
          if (auto* move = std::get_if<attachment>(&op.action)) {
            if (obj.parent == move->parent && obj.order == move->order)
              item.state = replay_state::already_satisfied;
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
          }
          auto checked = validate(next, false);
          if (!checked || next.empty() || (source && checked->roots.size() != 1))
            return conflict::hierarchy;
          out.swap(next);
          layout = std::move(checked);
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
      if (report) {
        item.instance_path = path;
        report->push_back(std::move(item));
      }
    }
    if (first)
      return caors::unexpected{*first};
    if (out.empty() || (source && layout->roots.size() != 1))
      return caors::unexpected{diagnostic{conflict::hierarchy, source}};
    if (!resolved_links(out))
      return caors::unexpected{diagnostic{conflict::reference, source}};
    return out;
  }
};
}
caors::result<scene_asset, diagnostic>
resolve_scene(const document& input, const prefab_library& library, replay_report* report) {
  if (report)
    report->clear();
  auto graph_result = resolver{library, report}.expand(input);
  if (!graph_result)
    return caors::unexpected{graph_result.error()};
  return scene_asset{std::move(*graph_result)};
}
caors::result<prefab_asset, diagnostic> resolve_prefab(asset::ref<prefab_asset> source,
                                                       const prefab_library& library,
                                                       replay_report* report) {
  if (report)
    report->clear();
  auto graph_result = resolver{library, report}.prefab(source.id());
  if (!graph_result)
    return caors::unexpected{graph_result.error()};
  return prefab_asset{std::move(*graph_result)};
}
}
