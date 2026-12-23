// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include <functional>
#include <gneiss/resource/scene/document.h>
#include <ranges>

namespace gneiss::scene::detail {
inline constexpr std::size_t component_limit = 262144;
inline guid element_id(const property_override& patch) {
  if (auto* add = std::get_if<insert_element>(&patch.action)) {
    return add->element.identity;
  }
  if (auto* move = std::get_if<move_element>(&patch.action)) {
    return move->identity;
  }
  if (auto* remove = std::get_if<remove_element>(&patch.action)) {
    return remove->identity;
  }
  return {};
}
inline bool valid_anchor(caors::sequence_anchor anchor, guid id) {
  using kind = caors::sequence_anchor_kind;
  switch (anchor.kind) {
  case kind::begin:
  case kind::end:
    return !anchor.relative_to;
  case kind::before:
  case kind::after:
    return anchor.relative_to && anchor.relative_to != id;
  }
  return false;
}
// 遍历实际持有者，迁移直接更新候选副本，不经展开地址反写。
auto all_overrides(auto& graph) {
  return std::views::iota(std::size_t{}, graph.prefab_instances.size() + 1) |
         std::views::transform([&graph](std::size_t i) -> auto& {
           return i < graph.prefab_instances.size() ? graph.prefab_instances[i].overrides
                                                    : graph.overrides;
         }) |
         std::views::join;
}
// 新增组件的完整描述与本地组件共用 Schema 捕获、校验和迁移。
std::optional<document_issue> visit_components(auto& doc, auto visit) {
  for (auto& obj : doc.objects)
    for (auto& part : obj.components)
      if (auto issue = visit(part, part.instance_id))
        return issue;
  for (auto& op : all_overrides(doc))
    if (auto* added = std::get_if<add_component>(&op.action))
      if (auto issue = visit(added->component, op.id))
        return issue;
  return {};
}
// 仅查询端可以观察当前层独立操作成功后的候选图。来源层仍须完整合成。
struct replay_observer {
  std::function<void(const override_entry&, replay_state)> record;
  std::function<void(const object_address&)> retire;
};
caors::result<graph, diagnostic> inspect_graph(const author_document&, guid, const prefab_library&,
                                               replay_report&, const replay_observer&);
std::optional<diagnostic>
validate_snapshot(const author_documents&, const reflection_generation&, guid,
                  const override_entry* expected = nullptr, graph* resolved = nullptr,
                  const std::function<bool(guid, const graph&)>& verify = {});
caors::result<graph, diagnostic> expand_for_unpack(guid, const prefab_library&,
                                                   std::map<std::vector<guid>, object_address>&);
void qualify_override(override_entry&, guid);
struct scoped_override {
  guid owner;
  const override_entry* op;
};
std::optional<std::vector<scoped_override>> ordered_overrides(const object_graph&);
std::optional<document_issue> validate_document(const author_document&);
// 作者记录的父边可能指向尚未展开的实例。完整层级检查留给合成阶段。
std::optional<caors::value> pack_local(const graph&);
std::optional<graph> unpack_local(const caors::value&);
std::optional<caors::value> write_address(const object_address&);
std::optional<object_address> read_address(const caors::value&);
}
