// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include <gneiss/resource/scene/document.h>
#include <ranges>

namespace gneiss::scene::detail {
// 遍历实际持有者，迁移直接更新候选副本，不经展开地址反写。
auto all_overrides(auto& graph) {
  return std::views::iota(std::size_t{}, graph.prefab_instances.size() + 1) |
         std::views::transform([&graph](std::size_t i) -> auto& {
           return i < graph.prefab_instances.size() ? graph.prefab_instances[i].overrides
                                                    : graph.overrides;
         }) |
         std::views::join;
}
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
