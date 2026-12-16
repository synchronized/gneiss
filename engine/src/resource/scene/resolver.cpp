// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "resource/scene/resolver.hpp"
#include <algorithm>
#include <set>

namespace gneiss::scene {
namespace {
using result = caors::result<graph, diagnostic>;
struct resolver {
  const prefab_library& library;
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
      auto child = prefab(item.source.id());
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
    for (auto& op : doc.overrides) {
      auto fail = [&](conflict reason) {
        return caors::unexpected{diagnostic{reason, source, op.id}};
      };
      if (!op.id || !operations.insert(op.id).second)
        return fail(conflict::identity);
      auto pos = layout->index.find(op.target);
      if (pos == layout->index.end())
        return fail(conflict::missing);
      auto& obj = out[pos->second];
      if (auto* patch = std::get_if<property_override>(&op.action)) {
        auto part =
            std::ranges::find(obj.components, patch->component, &component_record::instance_id);
        if (part == obj.components.end() || (patch->type && patch->type != part->type))
          return fail(conflict::missing);
        if (patch->path.empty() || std::ranges::any_of(patch->path, [](auto& step) {
              return std::holds_alternative<caors::index_step>(step);
            }))
          return fail(conflict::property);
        const caors::patch_operation replace{patch->path, caors::replace_value{patch->replacement}};
        auto changed = caors::apply_patch(part->data, std::span{&replace, 1});
        if (!changed)
          return fail(conflict::property);
        part->data = std::move(*changed);
      } else if (auto* link = std::get_if<bind_reference>(&op.action)) {
        if (!link->slot || !layout->index.contains(link->target.object))
          return fail(conflict::reference);
        obj.links[link->slot] = link->target;
      } else {
        if (!spend(out.size()))
          return fail(conflict::limit);
        if (auto* move = std::get_if<attachment>(&op.action)) {
          obj.parent = move->parent;
          obj.order = move->order;
        } else {
          std::set<object_address> removed{op.target};
          for (auto i = layout->ordered.rbegin(); i != layout->ordered.rend(); ++i) {
            auto& candidate = out[*i];
            if (candidate.parent && removed.contains(*candidate.parent))
              removed.insert(candidate.address);
          }
          std::erase_if(out, [&](auto& node) { return removed.contains(node.address); });
        }
        layout = validate(out, false);
        if (!layout)
          return fail(conflict::hierarchy);
      }
    }
    if (out.empty() || (source && layout->roots.size() != 1))
      return caors::unexpected{diagnostic{conflict::hierarchy, source}};
    if (!resolved_links(out))
      return caors::unexpected{diagnostic{conflict::reference, source}};
    return out;
  }
};
}
caors::result<scene_asset, diagnostic> resolve_scene(const document& input,
                                                     const prefab_library& library) {
  auto graph_result = resolver{library}.expand(input);
  if (!graph_result)
    return caors::unexpected{graph_result.error()};
  return scene_asset{std::move(*graph_result)};
}
caors::result<prefab_asset, diagnostic> resolve_prefab(asset::ref<prefab_asset> source,
                                                       const prefab_library& library) {
  auto graph_result = resolver{library}.prefab(source.id());
  if (!graph_result)
    return caors::unexpected{graph_result.error()};
  return prefab_asset{std::move(*graph_result)};
}
}
