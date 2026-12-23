// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include <caors/serialization/record_migration.h>
#include <gneiss/resource/scene/resolver.h>

namespace gneiss::scene {
enum class document_kind { scene, prefab };
using manifest = std::map<caors::stable_type_id, caors::serialization::data_schema>;
// 组件逻辑身份与描述记录类型可能不同。每项独立持有完整的历史描述图。
struct author_document {
  document_kind kind{};
  asset::ref<prefab_asset> base{};
  object_graph contents;
  manifest schemas;
};
enum class document_error {
  format,
  version,
  structure,
  schema,
  component,
  revision,
  path,
  removed
};
struct document_issue {
  document_error reason;
  caors::stable_type_id type{};
  guid entry{}, source{};
};
template <class T> using document_result = caors::result<T, document_issue>;
struct migration_route {
  std::vector<caors::serialization::data_schema> intermediate{};
  std::vector<caors::serialization::record_revision> revisions{};
};
using migration_routes = std::map<caors::stable_type_id, migration_route>;

// 输入值由调用方保留。解析不查询原生注册代，不展开实例或触发资产加载。
[[nodiscard]] document_result<caors::value> encode(const author_document&);
[[nodiscard]] document_result<author_document> read_document(const caors::value&);
[[nodiscard]] document_result<author_document> capture_document(document_kind, object_graph,
                                                                const reflection_generation&,
                                                                asset::ref<prefab_asset> base = {});
// 在副本上前向迁移。先验证历史快照，再同步升级组件数据与指向继承组件的覆盖路径。
[[nodiscard]] document_result<author_document>
migrate_document(const author_document&, const reflection_generation&,
                 const migration_routes& routes = {});
// 整批模板统一到同一个注册代。任一文档失败时，不交付部分升级的模板库。
[[nodiscard]] document_result<prefab_library>
migrate_library(const std::map<guid, author_document>&, const reflection_generation&,
                const migration_routes& routes = {});
}
