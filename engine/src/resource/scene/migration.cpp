// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "graph_codec.h"
#include <algorithm>
#include <caors/integration/math_type_declaration.h>
#include <gneiss/resource/media/mesh_renderer_description.h>
#include <set>

namespace gneiss::scene {
namespace {
namespace ser = caors::serialization;
using schema = ser::data_schema;
using type_id = caors::stable_type_id;
std::optional<schema> current(const reflection_generation& generation, type_id id) {
  if (id == mesh_renderer_description::component_type) {
    auto it = generation.description_schemas.find(mesh_renderer_description::schema);
    if (it == generation.description_schemas.end())
      return {};
    return it->second;
  }
  auto* entry = generation.components.find(id);
  if (!entry && id != caors::declared_stable_type_id<caors::transform>())
    return {};
  if (entry && !entry->ops.persistent())
    return {};
  auto it = generation.description_schemas.find(entry ? entry->description.stable_id() : id);
  if (it == generation.description_schemas.end())
    return {};
  return it->second;
}
// 按描述契约定位覆盖值的子图。目标对象可来自未展开的 Base，不能要求本地有实例。
std::optional<schema> leaf(const schema& root, const caors::value_path& path) {
  if (path.empty() || path.size() > 64)
    return {};
  auto nodes = root.nodes();
  auto index = root.root();
  for (auto& step : path) {
    if (auto* opt = std::get_if<ser::schema_optional>(&nodes[index]))
      index = opt->element;
    auto& node = nodes[index];
    if (auto* field = std::get_if<caors::property_step>(&step)) {
      auto* record = std::get_if<ser::schema_record>(&node);
      if (!record)
        return {};
      auto item = std::ranges::find(record->fields, field->name, &ser::schema_field::name);
      if (item == record->fields.end())
        return {};
      index = item->child;
    } else if (auto* id = std::get_if<caors::identity_step>(&step)) {
      auto* sequence = std::get_if<ser::schema_sequence>(&node);
      if (!sequence || sequence->mode != caors::sequence_mode::identified || !id->identity)
        return {};
      index = sequence->element;
    } else if (auto* key = std::get_if<caors::key_step>(&step)) {
      auto* map = std::get_if<ser::schema_map>(&node);
      if (!map || !root.sub_schema(map->key)->validate(key->key))
        return {};
      index = map->mapped;
    } else if (auto* tag = std::get_if<caors::tagged_step>(&step)) {
      auto* tagged = std::get_if<ser::schema_tagged>(&node);
      if (!tagged)
        return {};
      auto item = std::ranges::find(tagged->cases, tag->tag, &ser::schema_case::tag);
      if (item == tagged->cases.end())
        return {};
      index = item->child;
    } else
      return {};
  }
  return *root.sub_schema(index);
}
// 结构操作的路径指向容器，插入值按元素 Schema 校验和迁移。
std::optional<schema> payload_schema(const schema& root, const caors::value_path& path,
                                     const property_override& patch) {
  auto target = leaf(root, path);
  if (!target || std::holds_alternative<caors::value>(patch.action)) {
    return target;
  }
  auto id = detail::element_id(patch);
  auto index = target->root();
  auto nodes = target->nodes();
  if (auto* opt = std::get_if<ser::schema_optional>(&nodes[index])) {
    index = opt->element;
  }
  auto* sequence = std::get_if<ser::schema_sequence>(&nodes[index]);
  if (!id || !sequence || sequence->mode != caors::sequence_mode::identified) {
    return {};
  }
  if (auto* add = std::get_if<insert_element>(&patch.action);
      add && !detail::valid_anchor(add->anchor, id)) {
    return {};
  }
  if (auto* move = std::get_if<move_element>(&patch.action);
      move && !detail::valid_anchor(move->anchor, id)) {
    return {};
  }
  return *target->sub_schema(sequence->element);
}
auto payload(auto& patch) {
  if (auto* add = std::get_if<insert_element>(&patch.action)) {
    return &add->element.content;
  }
  return std::get_if<caors::value>(&patch.action);
}
bool same(const schema& a, const schema& b) {
  return a.root() == b.root() && std::ranges::equal(a.nodes(), b.nodes());
}
}
std::optional<document_issue> detail::validate_document(const author_document& doc) {
  if ((doc.kind != document_kind::scene && doc.kind != document_kind::prefab) ||
      (doc.kind == document_kind::scene && !doc.base.empty()))
    return document_issue{document_error::structure};
  std::set<guid> ids;
  for (auto& op : detail::all_overrides(doc.contents))
    if (!op.id || ids.size() >= 65536 || !ids.insert(op.id).second)
      return document_issue{document_error::structure, {}, op.id};
  if (!doc.contents.override_order.empty() && !detail::ordered_overrides(doc.contents))
    return document_issue{document_error::structure};
  if (auto issue = detail::visit_components(
          doc.contents, [&](auto& part, guid entry) -> std::optional<document_issue> {
            auto schema_it = doc.schemas.find(part.type);
            if (!part.instance_id || schema_it == doc.schemas.end() ||
                !schema_it->second.validate(part.data))
              return document_issue{document_error::component, part.type, entry};
            return {};
          }))
    return issue;
  for (auto& op : detail::all_overrides(doc.contents))
    if (auto* patch = std::get_if<property_override>(&op.action)) {
      auto it = doc.schemas.find(patch->type);
      if (!patch->component || it == doc.schemas.end())
        return document_issue{document_error::schema, patch->type, op.id};
      auto target = payload_schema(it->second, patch->path, *patch);
      auto* content = payload(*patch);
      if (!target || (content && !target->validate(*content)))
        return document_issue{document_error::path, patch->type, op.id};
    }
  return {};
}
document_result<author_document> capture_document(document_kind kind, object_graph contents,
                                                  const reflection_generation& generation,
                                                  asset::ref<prefab_asset> base) {
  author_document out{kind, base, std::move(contents), {}};
  auto add = [&](type_id id) {
    if (out.schemas.contains(id))
      return true;
    auto data = current(generation, id);
    return data && out.schemas.emplace(id, *data).second;
  };
  if (auto issue = detail::visit_components(
          out.contents, [&](auto& part, guid entry) -> std::optional<document_issue> {
            if (!add(part.type))
              return document_issue{document_error::schema, part.type, entry};
            return {};
          }))
    return caors::unexpected{*issue};
  for (auto& op : detail::all_overrides(out.contents))
    if (auto* patch = std::get_if<property_override>(&op.action); patch && !add(patch->type))
      return caors::unexpected{document_issue{document_error::schema, patch->type, op.id}};
  if (auto issue = detail::validate_document(out))
    return caors::unexpected{*issue};
  return out;
}
document_result<author_document> migrate_document(const author_document& input,
                                                  const reflection_generation& generation,
                                                  const migration_routes& routes,
                                                  const manifest& project) {
  manifest targets;
  for (const auto& [id, _] : input.schemas) {
    if (auto data = current(generation, id)) {
      targets.emplace(id, *data);
    } else if (auto it = project.find(id); it != project.end() &&
                                           id != mesh_renderer_description::component_type &&
                                           !generation.registry.resolve(id)) {
      targets.emplace(id, it->second);
    }
  }
  return migrate_document(input, targets, routes);
}

document_result<author_document> migrate_document(const author_document& input,
                                                  const manifest& targets,
                                                  const migration_routes& routes) {
  if (auto issue = detail::validate_document(input))
    return caors::unexpected{*issue};
  // 在已构造的操作上赋值，避免 GCC 14 在复制嵌套 variant 的异常清理路径中
  // 将尚未完成构造的 caors::value 判为未初始化。迁移只修改独立候选。
  auto copy_entries = [](const std::vector<override_entry>& entries) {
    std::vector<override_entry> result(entries.size());
    std::ranges::copy(entries, result.begin());
    return result;
  };
  const auto& graph = input.contents;
  author_document out{input.kind,
                      input.base,
                      {graph.objects, {}, copy_entries(graph.overrides), graph.override_order},
                      input.schemas};
  out.contents.prefab_instances.reserve(graph.prefab_instances.size());
  for (const auto& instance : graph.prefab_instances)
    out.contents.prefab_instances.push_back({instance.instance_id, instance.source,
                                             instance.placement, copy_entries(instance.overrides)});
  struct step {
    schema from, to;
    const ser::record_revision* revision;
    ser::record_migration chain;
    std::map<std::pair<std::size_t, std::size_t>, ser::record_migration> properties;
  };
  std::map<type_id, std::vector<step>> chains;
  for (auto& [id, old] : out.schemas) {
    auto found_target = targets.find(id);
    if (found_target == targets.end())
      return caors::unexpected{document_issue{document_error::schema, id}};
    const auto* target = &found_target->second;
    if (same(old, *target))
      continue;
    auto it = routes.find(id);
    if (it == routes.end() || it->second.intermediate.size() + 1 != it->second.revisions.size())
      return caors::unexpected{document_issue{document_error::revision, id}};
    auto& route = it->second;
    // 不同来源可能位于同一条链的不同位置。只匹配完整快照，不靠局部版本号猜测。
    std::size_t start = 0;
    for (std::size_t i = 0; i < route.intermediate.size(); ++i)
      if (same(old, route.intermediate[i]))
        start = i + 1;
    for (auto i = start; i < route.revisions.size(); ++i) {
      auto& next = i < route.intermediate.size() ? route.intermediate[i] : *target;
      auto& revision = route.revisions[i];
      const schema pair[]{old, next};
      auto chain = ser::record_migration::build(pair, std::span{&revision, 1});
      if (!chain)
        return caors::unexpected{document_issue{document_error::revision, id}};
      chains[id].push_back({old, next, &revision, *chain, {}});
      old = next;
    }
  }
  if (auto issue = detail::visit_components(
          out.contents, [&](auto& part, guid entry) -> std::optional<document_issue> {
            for (auto& item : chains[part.type]) {
              auto next = item.chain.migrate(part.data);
              if (!next)
                return document_issue{document_error::component, part.type, entry};
              part.data = std::move(*next);
            }
            return {};
          }))
    return caors::unexpected{*issue};
  for (auto& op : detail::all_overrides(out.contents)) {
    auto* patch = std::get_if<property_override>(&op.action);
    if (!patch)
      continue;
    for (auto& item : chains[patch->type]) {
      auto fail = [&](document_error reason) {
        return caors::unexpected{document_issue{reason, patch->type, op.id}};
      };
      auto mapped = item.chain.migrate_path(patch->path);
      using status = ser::path_mapping_status;
      if (mapped.status == status::removed)
        return fail(document_error::removed);
      if (mapped.status == status::unresolved)
        return fail(document_error::path);
      auto before = payload_schema(item.from, patch->path, *patch);
      auto after = payload_schema(item.to, mapped.path, *patch);
      if (!before || !after)
        return fail(document_error::path);
      patch->path = std::move(mapped.path);
      auto* content = payload(*patch);
      if (!content) {
        continue;
      }
      // 覆盖值也可能是整个嵌套记录。用同一步修订迁移子图，不能只改路径。
      auto key = std::pair{before->root(), after->root()};
      auto found = item.properties.find(key);
      if (found == item.properties.end()) {
        const schema pair[]{*before, *after};
        auto chain = ser::record_migration::build(pair, std::span{item.revision, 1});
        if (!chain)
          return fail(document_error::path);
        found = item.properties.emplace(key, *chain).first;
      }
      auto replacement = found->second.migrate(*content);
      if (!replacement)
        return fail(document_error::path);
      *content = std::move(*replacement);
    }
  }
  if (auto issue = detail::validate_document(out))
    return caors::unexpected{*issue};
  return out;
}
document_result<prefab_library> migrate_library(const std::map<guid, author_document>& docs,
                                                const reflection_generation& generation,
                                                const migration_routes& routes) {
  prefab_library library;
  for (auto& [id, doc] : docs) {
    if (!id || doc.kind != document_kind::prefab)
      return caors::unexpected{document_issue{document_error::structure, {}, {}, id}};
    auto result = migrate_document(doc, generation, routes);
    if (!result) {
      auto error = result.error();
      error.source = id;
      return caors::unexpected{error};
    }
    library.emplace(id, prefab_document{result->base, std::move(result->contents)});
  }
  return library;
}
}
