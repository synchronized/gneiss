// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include <algorithm>
#include <array>
#include <caors/data/identified_sequence.h>
#include <caors/integration/math_type_declaration.h>
#include <caors/serialization/json.h>
#include <caors/serialization/messagepack.h>
#include <gneiss/application/application.h>
#include <gneiss/function/scene/scene_instance.h>
#include <gneiss/resource/scene/document.h>
#include <gneiss/resource/scene/scene_record.h>
#include <iostream>
#include <source_location>

namespace {
using namespace gneiss;
using namespace gneiss::scene;
using namespace std::chrono_literals;
namespace ser = caors::serialization;
void check(bool ok, std::source_location where = std::source_location::current()) {
  if (!ok) {
    std::cerr << "场景检查失败 " << where.line() << std::endl;
    std::abort();
  }
}
constexpr auto weight_type = caors::stable_type_id::literal("3b7455f3-c761-478e-9955-891ff78fb52b");
constexpr auto root = guid::literal("c93bb069-37ec-4cb2-86f1-82d9fbabbd3c");
constexpr auto child = guid::literal("23748ace-a2a1-4861-8052-fafca9c8c7f1");
constexpr auto left = guid::literal("02142f60-4307-42b1-a555-8ba917dda5e7");
constexpr auto right = guid::literal("9c8449b8-6e78-466f-a405-9beccc68df92");
constexpr auto component = guid::literal("badfa71f-a298-41f3-a152-1ba092cc319a");
struct mesh_link {
  asset::ref<mesh> geometry;
  guid label{};
};
constexpr auto link_type = caors::stable_type_id::literal("0eafba21-33b6-4477-b2a1-9109339bc99b");
struct weight {
  int amount;
};
constexpr auto samples_type =
    caors::stable_type_id::literal("b32071ab-5fa2-42e0-aa57-934d742a6001");
struct samples {
  caors::identified_sequence<int> values;
  samples() = default;
  samples(const samples&) = default;
  samples& operator=(const samples&) = delete;
};
constexpr auto dependent_type =
    caors::stable_type_id::literal("db018e4c-f5c6-4986-a3eb-5eb012a3ee91");
struct dependent {
  asset::snapshot<prefab_asset> resource;
  static inline int live{};
  explicit dependent(asset::snapshot<prefab_asset> value) : resource(std::move(value)) { ++live; }
  dependent(const dependent&) = delete;
  ~dependent() { --live; }
};
}
namespace gneiss::ecs {
template <> struct component_traits<dependent> {
  using description = weight;
  static caors::task<std::optional<asset::snapshot<scene::prefab_asset>>>
  prepare_async(weight d, asset::manager& assets, std::uint32_t profile) {
    auto result = co_await assets.load_async(
        asset::ref<scene::prefab_asset>{d.amount == 3 ? right : child}, profile);
    if (!result)
      co_return std::nullopt;
    co_return std::move(*result);
  }
};
}
namespace {
bool register_types(caors::meta::registry_builder& builder) {
  if (builder.type<samples>(samples_type)
          .property<&samples::values>("values")(ser::field{.required = true})
          .capability<ecs::component>(
              {ecs::component_adapter::describe<samples>(ecs::component_role::authoring, true)})
          .metadata(ser::record{ser::record_policy::explicit_only, 2})
          .commit()
          .failed()) {
    return false;
  }
  if (builder.type<mesh_link>(link_type)
          .property<&mesh_link::geometry>("geometry")(ser::field{.required = true})
          .property<&mesh_link::label>("label")(ser::field{.required = true})
          .capability<ecs::component>(
              {ecs::component_adapter::describe<mesh_link>(ecs::component_role::authoring, true)})
          .metadata(ser::record{ser::record_policy::explicit_only, 1})
          .commit()
          .failed())
    return false;
  if (builder.type<dependent>(dependent_type)
          .capability<preparation>({preparation::describe<dependent>()})
          .capability<ecs::component>(
              {ecs::component_adapter::describe<dependent>(ecs::component_role::authoring, true)})
          .commit()
          .failed())
    return false;
  return !builder.type<weight>(weight_type)
              .property<&weight::amount>("amount")(ser::field{.required = true})
              .capability<ecs::component>(
                  {ecs::component_adapter::describe<weight>(ecs::component_role::authoring, true)})
              .metadata(ser::record{ser::record_policy::explicit_only, 2})
              .commit()
              .failed();
}
object_record object(guid id) { return {{{}, id}, {}, 0, "节点", true, {}}; }
void structural(const prefab_asset& prefab) {
  auto invalid = prefab;
  invalid.objects.front().parent.reset();
  check(!encode(invalid));
  invalid = prefab;
  invalid.objects.back().parent = object_address{{}, child};
  check(!encode(invalid));
  invalid = prefab;
  invalid.objects.front().parent = object_address{{}, left};
  check(!encode(invalid));
  invalid = prefab;
  invalid.objects.front().address.object_id = root;
  check(!encode(invalid));
  invalid = prefab;
  auto copy = invalid.objects.front().components.front();
  copy.instance_id = right;
  invalid.objects.front().components.push_back(copy);
  check(!encode(invalid));
}
void roundtrip(project_host& host, const prefab_asset& prefab, const scene_asset& source) {
  auto gen = host.reflection();
  auto packed = encode(source);
  check(bool(packed));
  auto text = ser::json::encode(*packed);
  check(bool(text));
  auto decoded = ser::json::decode(std::string_view{text->data(), text->size()});
  check(decoded && *decoded == *packed);
  auto built = gen->plan<scene_asset>()->construct(*decoded);
  check(built && built->try_cast<scene_asset>() &&
        built->try_cast<scene_asset>()->objects == source.objects);
  check(!gen->plan<prefab_asset>()->construct(*decoded));
  auto binary = ser::messagepack::encode(*encode(prefab));
  check(bool(binary));
  auto value = ser::messagepack::decode(binary->view());
  check(bool(value));
  auto result = gen->plan<prefab_asset>()->construct(*value);
  check(result && result->try_cast<prefab_asset>() &&
        result->try_cast<prefab_asset>()->objects == prefab.objects);
}
author_document persisted(const author_document& doc) {
  auto encoded = encode(doc);
  check(bool(encoded));
  auto json = ser::json::encode(*encoded);
  auto binary = ser::messagepack::encode(*encoded);
  check(json && binary);
  auto text = ser::json::decode(std::string_view{json->data(), json->size()});
  auto data = ser::messagepack::decode(binary->view());
  check(text && data);
  auto first = read_document(*text), second = read_document(*data);
  check(first && second && *encode(*first) == *encoded && *encode(*second) == *encoded);
  return std::move(*second);
}
void sequence_overrides(application& app, world& world) {
  using kind = caors::sequence_anchor_kind;
  auto& host = *app.project();
  auto& generation = *host.reflection();
  auto plan = generation.plan<samples>();
  samples source;
  check(plan && source.values.emplace(0, left, 1) && source.values.emplace(1, right, 2));
  auto data = plan->capture(caors::meta::make_any_ref(plan->root_type(), source));
  check(bool(data));
  object_graph base;
  base.objects.push_back(object(root));
  base.objects.front().components.push_back({component, samples_type, *data});
  auto original = capture_document(document_kind::prefab, base, generation);
  check(bool(original));
  object_graph scene;
  scene.prefab_instances = {{left, asset::ref<prefab_asset>{right}, {}}};
  auto& ops = scene.prefab_instances.front().overrides;
  const caors::value_path path{caors::property_step{"values"}};
  auto entry = [&](guid id, auto action) {
    return override_entry{id, {{}, root}, property_override{component, path, action, samples_type}};
  };
  ops = {entry(root, insert_element{{child, caors::value{std::int64_t{3}}}, {kind::before, right}}),
         entry(child, move_element{left, {kind::after, child}}),
         entry(component, remove_element{right}), entry(right, remove_element{right})};
  ops[1].dependencies = {root};
  auto captured = capture_document(document_kind::scene, scene, generation);
  check(bool(captured));
  auto saved = persisted(*captured);
  prefab_library library{{right, {{}, base}}};
  replay_report report;
  auto resolved = resolve_scene(saved.contents, library, &report);
  check(resolved && report.size() == 4 && report.back().state == replay_state::already_satisfied);
  auto pending = prepared::prepare(host, world, *resolved);
  auto& entities = world.entities();
  check(pending && pending->commit(entities));
  auto live = pending->view();
  object_address address{{left}, root};
  check(entities.inspect<samples>(live.find(entities, address), [](auto& value) {
    check(value.values.size() == 2 && value.values.identity_at(0) == child &&
          value.values.identity_at(1) == left && *value.values.find(child) == 3);
  }));
  check(live.unload(entities));
  author_documents docs{{left, saved}, {right, *original}};
  const component_address field_owner{address, component};
  property_address field{field_owner, path};
  auto snapshot = resolve_overrides(docs, left);
  check(snapshot && !snapshot->has_conflicts() && snapshot->objects() == resolved->objects &&
        snapshot->diagnostics().size() == 4);
  auto state = snapshot->query(field);
  check(state && state->state == override_state::partial && !state->has_conflict);
  field.path.push_back(caors::identity_step{child});
  auto local = snapshot->query(field);
  check(local && local->state == override_state::local);
  field.path.back() = caors::identity_step{right};
  auto removed = snapshot->query(field);
  check(removed && removed->state == override_state::partial && !removed->has_conflict);
  field.path = path;
  auto by_path = revert_property(docs, left, field, revert_scope::subtree, generation);
  check(!by_path && by_path.error().reason == conflict::missing);
  const std::array ids{root, child};
  auto blocked = revert_overrides(docs, left, std::span{ids}.first(1), generation);
  check(!blocked && blocked.error().reason == conflict::dependency);
  auto reverted = revert_overrides(docs, left, ids, generation);
  check(reverted && reverted->at(left).contents.prefab_instances.front().overrides.size() == 2);
  check(!apply_property_override(docs, left, root, right, generation));
  // 同一元素移动后仍按身份写回其值，不把重排误判为属性遮蔽。
  auto edits = docs;
  auto& changes = edits.at(left).contents.prefab_instances.front().overrides;
  changes = {entry(child, move_element{left, {kind::end}}),
             entry(root, caors::value{std::int64_t{8}})};
  std::get<property_override>(changes.back().action).path.push_back(caors::identity_step{left});
  auto applied = apply_property_override(edits, left, root, right, generation);
  check(applied && applied->at(right).contents.overrides.size() == 1 &&
        applied->at(left).contents.prefab_instances.front().overrides.size() == 1);
  // 字段改名时结构操作跟随容器路径，插入内容按元素类型迁移。
  auto historical = saved;
  auto schema = historical.schemas.at(samples_type);
  std::vector<ser::schema_node> nodes(schema.nodes().begin(), schema.nodes().end());
  auto& record = std::get<ser::schema_record>(nodes[schema.root()]);
  record.version = 1;
  record.fields.front().name = "old_values";
  historical.schemas.at(samples_type) = *ser::data_schema::build(nodes, schema.root());
  for (auto& op : historical.contents.prefab_instances.front().overrides) {
    std::get<property_override>(op.action).path = {caors::property_step{"old_values"}};
  }
  migration_routes routes;
  routes[samples_type].revisions.push_back({record.type, 1, 2, {{"old_values", "values"}}, {}});
  auto migrated = migrate_document(persisted(historical), generation, routes);
  check(migrated && *encode(*migrated) == *encode(saved));

  // Base 重新排序后仍按目标身份插入，不复用上次的位置。
  ops.resize(1);
  samples changed;
  check(changed.values.emplace(0, right, 2) && changed.values.emplace(1, left, 1));
  auto& part = library.at(right).contents.objects.front().components.front();
  part.data = *plan->capture(caors::meta::make_any_ref(plan->root_type(), changed));
  auto reordered = resolve_scene(scene, library);
  check(bool(reordered));
  auto values = caors::read_path(reordered->objects.front().components.front().data, path);
  check(values && values->as_sequence() && values->as_sequence()->identity_at(0) == child);
  // 新增失败后的依赖不能移动 Base 的同名元素。后续独立操作继续执行。
  ops = {entry(root, insert_element{{left, caors::value{std::int64_t{3}}}, {kind::end}}),
         entry(child, move_element{left, {kind::begin}}),
         entry(left, move_element{right, {kind::before, child}}),
         entry(right, move_element{child, {kind::end}}),
         entry(component, move_element{right, {kind::begin}})};
  ops[1].dependencies = {root};
  auto failed = resolve_scene(scene, library, &report);
  check(!failed && report.size() == 5 && report[0].reason == conflict::identity &&
        report[1].state == replay_state::dependency_failed && report[1].dependency == root &&
        report[2].reason == conflict::anchor_missing && report[3].reason == conflict::missing &&
        report[4].state == replay_state::already_satisfied);
  docs.at(left).contents = scene;
  field.path = path;
  auto conflicts = resolve_overrides(docs, left);
  check(conflicts && conflicts->has_conflicts() && conflicts->diagnostics().size() == 5 &&
        conflicts->diagnostics()[1].state == replay_state::dependency_failed &&
        conflicts->diagnostics()[1].dependency == root && conflicts->diagnostics()[1].failed_path &&
        conflicts->diagnostics()[2].reason == conflict::anchor_missing);
  auto conflict_state = conflicts->query(field);
  check(conflict_state && conflict_state->has_conflict);
  check(!snapshot->query(field)->has_conflict && snapshot->objects() == resolved->objects);
  ops = {entry(root, move_element{left, {kind::before, left}})};
  check(!capture_document(document_kind::scene, scene, generation) &&
        !resolve_scene(scene, library, &report) &&
        report.front().reason == conflict::invalid_anchor);
  ops = {entry(root, insert_element{{child, caors::value{true}}, {kind::end}})};
  check(!capture_document(document_kind::scene, scene, generation));
  ops = {entry(root, remove_element{{}})};
  check(!capture_document(document_kind::scene, scene, generation));
  ops = {entry(root, remove_element{left})};
  const std::array positional{caors::sequence_element{{}, caors::value{std::int64_t{1}}}};
  const std::array fields{caors::record_field{
      "values", *caors::value::sequence(caors::sequence_mode::positional, positional)}};
  part.data = *caors::value::record(samples_type.value(), fields);
  check(!resolve_scene(scene, library, &report) && report.front().reason == conflict::property);
}
void reused_instance(const reflection_generation& generation, const prefab_asset& prefab) {
  using ref = asset::ref<prefab_asset>;
  auto base = capture_document(document_kind::prefab, object_graph{prefab.objects}, generation);
  check(bool(base));
  auto replacement = *base;
  auto& value = replacement.contents.objects.front().components.front().data;
  const caors::value_path path{caors::property_step{"amount"}};
  const caors::patch_operation change{path, caors::replace_value{caors::value{std::int64_t{7}}}};
  value = *caors::apply_patch(value, std::span{&change, 1});
  const object_address target{{left}, child};
  const component_address field_owner{target, component};
  const property_address field{field_owner, path};
  auto edit = [&](guid id, std::int64_t amount) {
    return override_entry{id, target,
                          property_override{component, path, caors::value{amount}, weight_type}};
  };
  object_graph scene;
  scene.objects = {object(root)};
  scene.prefab_instances = {{left, ref{left}, {}}};
  scene.overrides = {edit(root, 7),
                     {left, {{}, left}, remove_prefab_instance{}},
                     {right, {{}, left}, add_prefab_instance{ref{right}, {}}}};
  auto saved = capture_document(document_kind::scene, scene, generation);
  check(bool(saved));
  author_documents docs{{component, persisted(*saved)}, {left, *base}, {right, replacement}};
  auto& ops = docs.at(component).contents.overrides;
  // 旧操作与当前模板恰好同值，不能据此确定来源或写回资格。
  auto stale = apply_property_override(docs, component, root, left, generation);
  check(!stale && stale.error().reason == conflict::scope_violation);
  auto snapshot = resolve_overrides(docs, component);
  check(snapshot && snapshot->diagnostics().size() == 3 && !snapshot->has_conflicts() &&
        snapshot->query(field)->state == override_state::inherited);
  auto absent = revert_property(docs, component, field, revert_scope::exact, generation);
  check(!absent && absent.error().reason == conflict::missing);
  ops.push_back(edit(child, 7));
  auto wrong = apply_property_override(docs, component, child, left, generation);
  check(!wrong && wrong.error().reason == conflict::scope_violation);
  ops.back() = edit(child, 11);
  auto applied = apply_property_override(docs, component, child, right, generation);
  check(applied && applied->at(left).contents.overrides.empty() &&
        applied->at(right).contents.overrides.back().id == child &&
        applied->at(component).contents.overrides.size() == 3);
  auto reverted = revert_property(docs, component, field, revert_scope::subtree, generation);
  check(reverted && reverted->at(component).contents.overrides.size() == 3 &&
        reverted->at(component).contents.overrides.front().id == root &&
        query_override(*reverted, component, field)->state == override_state::inherited);
  ops[1] = {left, {{left}, root}, remove_subtree{}};
  ops.pop_back();
  check(query_override(docs, component, field)->state == override_state::inherited);
  // 删除失败不会提前清掉原实例的索引。
  ops.pop_back();
  ops.back().dependencies = {right};
  auto failed = resolve_overrides(docs, component);
  check(failed && failed->has_conflicts() && failed->query(field)->state == override_state::direct);
  // 同一对象删除组件后重新添加相同身份，也不能把旧值写回模板。
  ops = {edit(root, 7),
         {component, {{left}, root}, bind_reference{component, {target, {}}}},
         {left, target, remove_component{component}},
         {right, target, add_component{replacement.contents.objects.front().components.front()}}};
  auto rebuilt = resolve_overrides(docs, component);
  check(rebuilt && !rebuilt->has_conflicts() &&
        rebuilt->query(field)->state == override_state::local);
  check(!apply_property_override(docs, component, root, left, generation));
  check(!revert_property(docs, component, field, revert_scope::exact, generation));
}
void replay_budget() {
  object_graph doc;
  doc.objects.push_back(object(root));
  auto& node = doc.objects.front();
  // 先用 1020 次尾部查询消耗大部分 2^22 预算。剩余 8066 足够复制组件和原链接，
  // 但不足以再复制 1020 条新链接。只用一个对象即可覆盖三种边界。
  for (unsigned i = 0; i < 4096; ++i) {
    auto id = guid::v5(component, std::to_string(i));
    node.components.push_back({id, caors::stable_type_id{id}, {}});
    if (i < 3200) {
      node.links.emplace(id, component_address{node.address, {}});
    }
  }
  const component_address last{node.address, node.components.back().instance_id};
  for (unsigned i = 0; i < 1020; ++i) {
    auto slot = guid::v5(left, std::to_string(i));
    doc.overrides.push_back({slot, node.address, bind_reference{slot, last}});
  }
  doc.overrides.push_back({right, node.address, hierarchy_attachment{{}, 1}});
  auto exceeded = resolve_scene(doc, {});
  check(!exceeded && exceeded.error().reason == conflict::limit && exceeded.error().entry == right);
  auto& order = std::get<hierarchy_attachment>(doc.overrides.back().action).order;
  order = 0;
  replay_report report;
  auto unchanged = resolve_scene(doc, {}, &report);
  check(unchanged && report.back().state == replay_state::already_satisfied);
  order = 1;
  for (auto& op : doc.overrides) {
    if (auto* link = std::get_if<bind_reference>(&op.action)) {
      link->slot = component;
    }
  }
  auto changed = resolve_scene(doc, {});
  check(changed && changed->objects.front().order == 1 &&
        changed->objects.front().links.size() == 3201);
}
void inspect_properties(const reflection_generation& generation, const prefab_asset& prefab) {
  auto source = capture_document(document_kind::prefab, object_graph{prefab.objects}, generation);
  check(bool(source));
  auto& pose = prefab.objects.back().components.back();
  const caors::value_path translation{caors::property_step{"translation"}};
  const caors::value_path x{caors::property_step{"translation"}, caors::property_step{"x"}};
  const component_address field_owner{object_address{{left}, root}, right};
  const property_address field{field_owner, x}, group{field_owner, translation};
  object_graph level;
  auto ref = asset::ref<prefab_asset>{left};
  level.prefab_instances = {{left, ref, {}}, {right, ref, {}}};
  auto& ops = level.prefab_instances.front().overrides;
  // 与来源值完全相同也必须保留显式意图。
  ops.push_back(
      {root, {{}, root}, property_override{right, x, *caors::read_path(pose.data, x), pose.type}});
  auto scene = capture_document(document_kind::scene, level, generation);
  check(bool(scene));
  author_documents docs{{left, *source}, {right, persisted(*scene)}};
  auto resolution = resolve_overrides(docs, right);
  check(resolution && !resolution->has_conflicts() && resolution->diagnostics().size() == 1 &&
        resolution->diagnostics().front().state == replay_state::already_satisfied);
  auto direct = resolution->query(field);
  check(direct && direct->state == override_state::direct && !direct->has_conflict);
  auto partial = resolution->query(group);
  check(partial && partial->state == override_state::partial);
  auto local = query_override(docs, left, {{{{}, root}, right}, x});
  check(local && local->state == override_state::local);
  auto sibling = field;
  sibling.component.object.instance_path = {right};
  auto inherited = resolution->query(sibling);
  check(inherited && inherited->state == override_state::inherited);
  check(!revert_property(docs, right, group, revert_scope::exact, generation));
  auto reverted = revert_property(docs, right, group, revert_scope::subtree, generation);
  check(reverted && query_override(*reverted, right, field)->state == override_state::inherited);
  auto& changes = docs.at(right).contents.prefab_instances.front().overrides;
  changes.push_back({child,
                     {{}, root},
                     property_override{right, translation,
                                       *caors::read_path(pose.data, translation), pose.type}});
  auto ancestor = query_override(docs, right, field);
  check(ancestor && ancestor->state == override_state::ancestor && ancestor->owner_path &&
        ancestor->owner_path->size() == 1);
  auto denied = revert_property(docs, right, field, revert_scope::subtree, generation);
  check(!denied && denied.error().entry == child && changes.size() == 2);
  auto exact = revert_property(docs, right, group, revert_scope::exact, generation);
  check(exact && query_override(*exact, right, field)->state == override_state::direct);
  changes.pop_back();
  changes.front().dependencies = {component};
  auto failed = query_override(docs, right, field);
  check(failed && failed->state == override_state::direct && failed->has_conflict);
  auto independent = query_override(docs, right, sibling);
  check(independent && !independent->has_conflict &&
        independent->state == override_state::inherited);
  check(!resolve_scene(docs.at(right).contents, {{left, {{}, source->contents}}}));
  check(bool(revert_property(docs, right, field, revert_scope::exact, generation)));
  auto invalid = field;
  invalid.path = {caors::index_step{0}};
  check(!query_override(docs, right, invalid));
  auto failed_snapshot = resolve_overrides(docs, right);
  check(failed_snapshot && failed_snapshot->has_conflicts() &&
        failed_snapshot->query(group)->has_conflict);
  auto y = field;
  y.path.back() = caors::property_step{"y"};
  auto other = failed_snapshot->query(y);
  check(other && other->state == override_state::inherited && !other->has_conflict);
  // 来源层即使在两个放置点复用相同操作 ID，也不能污染当前层的属性索引。
  changes.clear();
  docs.at(left).contents.overrides = ops;
  auto repeated = resolve_overrides(docs, right);
  check(repeated && repeated->diagnostics().size() == 2 &&
        repeated->query(field)->state == override_state::inherited &&
        repeated->query(sibling)->state == override_state::inherited);
  docs.at(left).contents.overrides.front().dependencies = {component};
  auto broken = resolve_overrides(docs, right);
  check(!broken && broken.error().source == left && broken.error().entry == root);
  docs.clear();
  auto retained = std::move(*resolution);
  check(retained.query(field)->state == override_state::direct && !retained.query(invalid) &&
        retained.diagnostics().size() == 1 && retained.objects().size() == 4);
  check(!resolve_overrides(docs, right));
}
void scan_graph(const reflection_generation& generation, const prefab_asset& prefab) {
  auto plan = generation.plan<mesh_link>();
  check(static_cast<bool>(plan));
  mesh_link value{.geometry = asset::ref<mesh>{right}, .label = right};
  auto data = plan->capture(caors::meta::make_any_ref(plan->root_type(), value));
  check(static_cast<bool>(data));
  auto copy = prefab;
  copy.objects.front().components.push_back(
      {.instance_id = left, .type = link_type, .data = *data});
  // 两者存储值相同，往返后的独立描述必须保留引用语义。
  auto document =
      capture_document(document_kind::prefab, object_graph{.objects = copy.objects}, generation);
  check(static_cast<bool>(document));
  auto saved = persisted(*document);
  copy.objects = saved.contents.objects;
  auto& payload = copy.objects.front().components.back().data;
  const auto* geometry = payload.find_field("geometry");
  const auto* label = payload.find_field("label");
  check(geometry != nullptr && label != nullptr && geometry->content == label->content);
  graph objects;
  check(append_prefab(objects, copy, left) && append_prefab(objects, copy, right));
  auto hits = scan_references(objects, generation);
  if (!hits) {
    check(false);
    return;
  }
  check(hits->links.size() == 4 && hits->components.size() == 2);
  for (auto& link : hits->links) {
    check(link.from.instance_path == link.target.object.instance_path);
  }
  for (auto& hit : hits->components) {
    check(
        hit.occurrence.id == right && hit.occurrence.domain == caors::type_id_of<asset::domain>() &&
        hit.occurrence.target_type == caors::type_id_of<mesh>() && hit.from.component_id == left &&
        hit.occurrence.path.size() == 1 && hit.occurrence.path.front() == "geometry");
  }
  check(hits->components[0].from.object != hits->components[1].from.object);
  auto detached = scan_component_references(objects, saved.schemas);
  check(detached && detached->size() == hits->components.size());
  for (std::size_t i = 0; i < hits->components.size(); ++i) {
    const auto& item = detached->at(i);
    const auto& native = hits->components[i];
    check(item.from == native.from && item.occurrence.id == right &&
          item.occurrence.declaration == native.occurrence.declaration &&
          !item.occurrence.location.map_key && item.occurrence.location.path.size() == 1 &&
          std::get<caors::property_step>(item.occurrence.location.path.front()).name == "geometry");
  }
  check(!scan_component_references(objects, {}));
  auto opaque = saved.schemas;
  opaque.at(link_type) =
      ser::data_schema::build(std::array<ser::schema_node, 1>{ser::schema_opaque{false}}).value();
  check(!scan_component_references(objects, opaque));
  value.geometry = {};
  auto empty = plan->capture(caors::meta::make_any_ref(plan->root_type(), value));
  check(static_cast<bool>(empty));
  payload = *empty;
  auto no_hits = scan_references(copy.objects, generation);
  check(no_hits && no_hits->components.empty());
  auto detached_empty = scan_component_references(copy.objects, saved.schemas);
  check(detached_empty && detached_empty->empty());
  auto broken = objects;
  broken.front().links.at(component).object.object_id = left;
  check(!scan_component_references(broken, saved.schemas));
  check(!scan_references(broken, generation));
  broken = objects;
  broken.front().components.back().data = {};
  check(!scan_component_references(broken, saved.schemas));
  check(!scan_references(broken, generation));
  objects.back().components.front().data = {};
  check(!scan_references(objects, generation));
}
void history(application& app, world& world, const prefab_asset& prefab) {
  auto& host = *app.project();
  auto& generation = *host.reflection();
  auto source = capture_document(document_kind::prefab, object_graph{prefab.objects}, generation);
  check(bool(source));
  check(source->schemas.at(weight_type).nodes().data() ==
        generation.description_schemas.at(weight_type).nodes().data());
  auto original = persisted(*source);
  auto current = original.schemas.at(weight_type);
  auto nodes = current.nodes();
  std::vector<ser::schema_node> historical(nodes.begin(), nodes.end());
  auto& record = std::get<ser::schema_record>(historical[current.root()]);
  check(record.version == 2 && record.fields.size() == 1);
  record.version = 1;
  record.fields.front().name = "old_amount";
  record.fields.push_back({"gone", record.fields.front().child, false});
  auto old = ser::data_schema::build(historical, current.root());
  check(bool(old));
  auto& part = original.contents.objects.front().components.front();
  caors::record_field fields[] = {{"old_amount", part.data.find_field("amount")->content}};
  part.data = *caors::value::record(record.type, fields);
  original.schemas.at(weight_type) = *old;
  auto base = persisted(original);
  author_document addition{document_kind::scene, {}, {}, {{weight_type, *old}}};
  addition.contents.objects.push_back(object(root));
  addition.contents.overrides.push_back({child, {{}, root}, add_component{part}});
  check(!migrate_document(base, generation));
  migration_routes routes;
  routes[weight_type].revisions.push_back(
      {record.type, 1, 2, {{"old_amount", "amount"}}, {"gone"}});
  auto migrated_addition = migrate_document(persisted(addition), generation, routes);
  check(migrated_addition &&
        std::get<add_component>(migrated_addition->contents.overrides.front().action).component ==
            prefab.objects.front().components.front());
  // 仅使用往返序列化后的描述图，迁移不查询项目注册表。
  auto exported = persisted(*source).schemas;
  auto detached = migrate_document(base, exported, routes);
  check(detached && *encode(*detached) == *encode(*source));
  auto missing = migrate_document(base, manifest{}, routes);
  check(!missing && missing.error().reason == document_error::schema);
  auto malformed = base;
  malformed.contents.objects.front().components.front().data = {};
  auto invalid_schema_data = migrate_document(malformed, exported, routes);
  check(!invalid_schema_data && invalid_schema_data.error().reason == document_error::component);
  auto standalone = build_generation();
  check(standalone && !scan_references(detached->contents.objects, *standalone));
  auto offline = migrate_document(base, *standalone, routes, exported);
  check(offline && *encode(*offline) == *encode(*source));
  auto flat = encode(prefab_asset{offline->contents.objects});
  check(flat && validate_cook_graph(*flat, document_kind::prefab, *standalone, exported));
  check(!validate_cook_graph(*flat, document_kind::scene, *standalone, exported));
  check(!validate_cook_graph(*flat, document_kind::prefab, *standalone, {}));
  // 正式 Cook 还会调用运行时加载器验证组件目录和依赖。对照同一份已迁移数据。
  auto payload = ser::json::encode(*encode(prefab_asset{detached->contents.objects}));
  check(bool(payload));
  auto accepts = [&](const reflection_generation& types) {
    auto loader = types.loaders.find(prefab_asset::type);
    auto bytes = std::as_bytes(std::span{payload->data(), payload->size()});
    return loader && bool(loader->ops.build()(types, bytes, asset::encoding::json));
  };
  check(!accepts(*standalone) && accepts(generation));
  auto upgraded = migrate_document(base, generation, routes);
  check(upgraded && upgraded->contents.objects == prefab.objects &&
        *encode(*upgraded) == *encode(*source));
  check(base.contents.objects.front().components.front().data.find_field("old_amount") != nullptr);
  author_document variant{
      document_kind::prefab, asset::ref<prefab_asset>{left}, {}, {{weight_type, *old}}};
  auto& operations = variant.contents.overrides;
  operations.push_back({root,
                        {{}, child},
                        property_override{component,
                                          {caors::property_step{"old_amount"}},
                                          caors::value{std::int64_t{13}},
                                          weight_type}});
  auto updated = migrate_document(persisted(variant), generation, routes);
  check(updated && updated->contents.overrides.front().id == root);
  auto detached_variant = migrate_document(persisted(variant), exported, routes);
  check(detached_variant && *encode(*detached_variant) == *encode(*updated));
  auto library = migrate_library({{left, base}, {right, variant}}, generation, routes);
  check(bool(library));
  // 两个实例共享同一个来源，只有左侧需要迁移自己的属性覆盖。
  author_document pair{document_kind::scene, {}, {}, {{weight_type, *old}}};
  auto& g = pair.contents;
  g.prefab_instances = {{left, asset::ref<prefab_asset>{left}, {}, operations},
                        {right, asset::ref<prefab_asset>{left}, {}}};
  g.overrides = {
      {child, {{right}, root}, bind_reference{component, {{{left}, child}, component}}, {root}}};
  g.override_order = {root, child};
  auto pair_bytes = encode(pair);
  auto migrated = migrate_document(pair, generation, routes);
  check(pair_bytes && *encode(pair) == *pair_bytes);
  check(migrated && migrated->contents.override_order == g.override_order &&
        migrated->contents.overrides.front().dependencies == g.overrides.front().dependencies);
  auto pair_roundtrip = migrate_document(persisted(pair), generation, routes);
  check(pair_roundtrip && *encode(*pair_roundtrip) == *encode(*migrated));
  check(migrated && migrated->contents.prefab_instances[0].overrides.size() == 1);
  auto saved = capture_document(document_kind::scene, migrated->contents, generation);
  check(saved && saved->schemas.contains(weight_type));
  replay_report trace;
  auto combined = resolve_scene(persisted(*saved).contents, *library, &trace);
  check(combined && trace.size() == 2 && trace[0].instance_path == std::vector{left} &&
        trace[1].instance_path.empty());
  auto prepared_pair = prepared::prepare(host, world, *combined);
  auto& entities = world.entities();
  check(prepared_pair && prepared_pair->commit(entities));
  auto live = prepared_pair->view();
  auto first = live.find(entities, object_address{{left}, child});
  auto second = live.find(entities, object_address{{right}, child});
  auto bound = live.bound(entities, {{right}, root}, component);
  check(bound && bound->entity == first &&
        entities.inspect<weight>(first, [](auto& v) { check(v.amount == 13); }) &&
        entities.inspect<weight>(second, [](auto& v) { check(v.amount == 3); }) &&
        live.unload(entities));
  saved->contents.override_order = {root, child};
  author_documents docs{{left, *source}, {right, *updated}, {component, *saved}};
  const component_address amount_owner{object_address{{left}, child}, component};
  const property_address amount{amount_owner, {caors::property_step{"amount"}}};
  auto whole = query_override(docs, component, {amount.component, {}});
  check(whole && whole->state == override_state::partial);
  auto guarded = revert_property(docs, component, amount, revert_scope::exact, generation);
  check(!guarded && guarded.error().reason == conflict::dependency &&
        guarded.error().entry == child);
  const guid both[]{root, child};
  auto rejected = revert_overrides(docs, component, std::span{both}.first(1), generation);
  check(!rejected && rejected.error().reason == conflict::dependency &&
        rejected.error().entry == child);
  auto reverted = revert_overrides(docs, component, both, generation);
  check(reverted && reverted->at(component).contents.override_order.empty() &&
        reverted->at(component).contents.prefab_instances.front().overrides.empty() &&
        reverted->at(component).contents.overrides.empty());
  auto blocked = apply_property_override(docs, component, root, left, generation);
  check(!blocked && blocked.error().reason == conflict::dependency);
  auto& authored = docs.at(component).contents;
  authored.overrides.clear();
  authored.override_order.clear();
  authored.prefab_instances.front().source = asset::ref<prefab_asset>{right};
  auto& op = authored.prefab_instances.front().overrides.front();
  op.id = child;
  // Variant 和实例显式写入相同值，仍不能越过 Variant 改写共享 Base。
  auto same = encode(docs.at(component));
  auto masked = apply_property_override(docs, component, child, left, generation);
  check(!masked && masked.error().reason == conflict::property &&
        *encode(docs.at(component)) == *same && docs.at(left).contents.overrides.empty());
  auto direct = docs;
  auto& scene = direct.at(component).contents;
  scene.prefab_instances.front().source = asset::ref<prefab_asset>{left};
  // 同一文档中，另一实例的同值写入不遮蔽当前实例。
  scene.overrides.push_back(op);
  scene.overrides.back().id = root;
  scene.overrides.back().target.instance_path = {right};
  auto independent = apply_property_override(direct, component, child, left, generation);
  check(independent && independent->at(left).contents.overrides.back().id == child &&
        independent->at(component).contents.overrides.size() == 1);
  scene.overrides.back().target.instance_path = {left};
  auto local = apply_property_override(direct, component, child, left, generation);
  check(!local && local.error().reason == conflict::property && local.error().entry == child);
  std::get<property_override>(op.action).action = caors::value{std::int64_t{19}};
  auto prior = encode(docs.at(component));
  auto shadowed = apply_property_override(docs, component, child, left, generation);
  check(!shadowed && shadowed.error().reason == conflict::property &&
        *encode(docs.at(component)) == *prior && docs.at(left).contents.overrides.empty());
  docs.emplace(child, *source);
  auto unrelated = apply_property_override(docs, component, child, child, generation);
  check(!unrelated && unrelated.error().reason == conflict::scope_violation);
  auto applied = apply_property_override(docs, component, child, right, generation);
  check(applied && applied->at(component).contents.prefab_instances.front().overrides.empty() &&
        persisted(applied->at(right)).contents.overrides.back().id == child);
  auto inherited = apply_property_override(docs, right, root, left, generation);
  check(inherited && inherited->at(right).contents.overrides.empty() &&
        inherited->at(left).contents.overrides.front().id == root);
  g.override_order.clear();
  g.overrides.front().id = root;
  check(!encode(pair));
  auto resolved = resolve_prefab(asset::ref<prefab_asset>{right}, *library);
  check(bool(resolved));
  // Base 仍在 v1，Variant 已单独升级到 v2。两条迁移路径应得到同一份展开图。
  author_documents mixed{{left, base}, {right, persisted(*updated)}};
  auto upgraded_library = migrate_library(mixed, generation, routes);
  check(bool(upgraded_library));
  auto mixed_result = resolve_prefab(asset::ref<prefab_asset>{right}, *upgraded_library);
  check(mixed_result && mixed_result->objects == resolved->objects);
  auto& broken = mixed.at(left).contents.objects.front().components.front();
  caors::record_field invalid[] = {{"old_amount", caors::value{true}}};
  broken.data = *caors::value::record(record.type, invalid);
  auto before = broken.data;
  auto rejected_value = migrate_library(mixed, generation, routes);
  check(!encode(mixed.at(left)) && !rejected_value && rejected_value.error().source == left &&
        rejected_value.error().reason == document_error::component && broken.data == before &&
        *encode(mixed.at(right)) == *encode(*updated));
  auto pending = prepared::prepare(host, world, *resolved);
  auto& data = world.entities();
  check(pending && pending->commit(data));
  auto view = pending->view();
  auto entity = view.find(data, object_address{{}, child});
  check(data.inspect<weight>(entity, [](auto& v) { check(v.amount == 13); }) && view.unload(data));
  std::get<property_override>(operations.front().action).path = {caors::property_step{"gone"}};
  auto removed = migrate_document(persisted(variant), generation, routes);
  check(!removed && removed.error().reason == document_error::removed &&
        removed.error().entry == root);
  author_documents removed_path{{left, base}, {right, variant}};
  auto prior_path = encode(variant);
  auto failed = migrate_library(removed_path, generation, routes);
  check(!failed && failed.error().source == right && failed.error().entry == root && prior_path &&
        *encode(removed_path.at(right)) == *prior_path &&
        *encode(removed_path.at(left)) == *encode(base));
  operations.push_back(operations.front());
  check(!encode(variant));
  variant.schemas.clear();
  check(!encode(variant));
  auto encoded = encode(original);
  std::vector<caors::record_field> legacy;
  for (auto& field : encoded->as_record()->fields)
    if (field.name != "order")
      legacy.push_back(field);
  auto incomplete = caors::value::record(encoded->as_record()->type, legacy);
  check(incomplete && !read_document(*incomplete));
  auto v1 = caors::replace_path(*incomplete, caors::value_path{caors::property_step{"version"}},
                                caors::value{1u});
  check(bool(v1));
  auto restored = read_document(*v1);
  check(restored && *encode(*restored) == *encoded);
  auto future = caors::replace_path(*encoded, caors::value_path{caors::property_step{"version"}},
                                    caors::value{3u});
  check(future && read_document(*future).error().reason == document_error::version);
  object_graph level;
  level.prefab_instances.push_back({left, asset::ref<prefab_asset>{right}, {}});
  level.objects.push_back(object(root));
  level.objects.front().parent = object_address{{left}, root};
  level.overrides = {{root, {{}, root}, hierarchy_attachment{{}, 5}},
                     {child, {{}, root}, bind_reference{component, {{{left}, child}, component}}},
                     {component, {{left}, root}, remove_subtree{}}};
  level.overrides.back().dependencies = {child};
  auto scene_doc = capture_document(document_kind::scene, level, generation);
  check(bool(scene_doc));
  auto loaded = persisted(*scene_doc);
  check(loaded.contents.prefab_instances.front().instance_id == left &&
        loaded.contents.overrides.size() == 3 &&
        loaded.contents.overrides.back().dependencies == std::vector{child});
}
void instance_overrides(application& app, world& world, const prefab_asset& prefab) {
  using ref = asset::ref<prefab_asset>;
  auto& host = *app.project();
  prefab_library library;
  library[left].contents.objects = prefab.objects;
  object_graph doc;
  doc.objects = {object(root)};
  const object_address parent{{}, root};
  doc.prefab_instances.push_back({left, ref{left}, {parent, 0}});
  doc.overrides = {
      {root,
       {{}, right},
       add_prefab_instance{ref{left},
                           {parent, sibling_position::before, prefab_instance_address{{}, left}}}},
      {child, {{}, right}, move_prefab_instance{{parent, sibling_position::last}}, {root}}};
  auto captured = capture_document(document_kind::scene, doc, *host.reflection());
  check(bool(captured));
  replay_report report;
  auto result = resolve_scene(persisted(*captured).contents, library, &report);
  check(result && result->objects.size() == 5 && report.size() == 2 &&
        report.back().state == replay_state::applied);
  auto staged = prepared::prepare(host, world, *result);
  auto& data = world.entities();
  check(staged && staged->commit(data));
  auto live = staged->view();
  auto first = live.find(data, object_address{{left}, root});
  auto second = live.find(data, object_address{{right}, root});
  auto bound = live.bound(data, {{right}, root}, component);
  check(first != second && data.children(live.find(data, parent)) == std::vector{first, second} &&
        bound && bound->entity == live.find(data, object_address{{right}, child}) &&
        live.unload(data));
  doc.overrides.push_back({component, {{}, right}, remove_prefab_instance{}, {child}});
  auto removed = capture_document(document_kind::scene, doc, *host.reflection());
  check(bool(removed));
  auto reduced = resolve_scene(persisted(*removed).contents, library);
  check(reduced && reduced->objects.size() == 3);
  doc.objects.front().links[component] = {{{right}, root}, {}};
  check(!resolve_scene(doc, library, &report) && report.back().reason == conflict::reference);
  doc.objects.front().links.clear();
  doc.overrides.front().target.object_id = left;
  check(!resolve_scene(doc, library, &report) && report[0].reason == conflict::identity &&
        report[1].state == replay_state::dependency_failed);
  doc.overrides = {{root, {{}, left}, remove_prefab_instance{}}};
  doc.objects.push_back(object(child));
  doc.objects.back().parent = object_address{{left}, root};
  check(!resolve_scene(doc, library, &report) &&
        report.front().reason == conflict::scope_violation);
  doc.objects.pop_back();
  // 删除完整实例子树后可以复用实例身份，不能留下旧根索引。
  doc.overrides = {{root, {{left}, root}, remove_subtree{}},
                   {child, {{}, left}, add_prefab_instance{ref{left}, {parent}}, {root}}};
  auto replaced = resolve_scene(doc, library);
  check(replaced && replaced->objects.size() == 3);
  // 已重挂到外部的成员不能随根索引一起丢失。
  doc.overrides = {{component, {{left}, child}, bind_reference{component, {parent, {}}}},
                   {root, {{left}, child}, hierarchy_attachment{parent, 1}},
                   {child, {{left}, root}, remove_subtree{}, {root}}};
  check(!resolve_scene(doc, library, &report) && report.back().reason == conflict::scope_violation);
  // 首次放置在不存在的锚点之前，失败不应占用实例身份。
  doc.overrides = {{root,
                    {{}, right},
                    add_prefab_instance{
                        ref{left}, {parent, sibling_position::before, object_address{{}, child}}}},
                   {child, {{}, right}, add_prefab_instance{ref{left}, {parent}}}};
  check(!resolve_scene(doc, library, &report) &&
        report.front().reason == conflict::anchor_missing &&
        report.back().state == replay_state::applied);
  auto& local = doc.prefab_instances.front().overrides;
  local = {{child, {{}, right}, add_prefab_instance{ref{left}, {parent}}}};
  doc.overrides = {{root, {{left}, right}, remove_prefab_instance{}, {child}}};
  check(bool(resolve_scene(doc, library, &report)) && report.size() == 2);
  library[right].contents.objects = {object(root)};
  library[right].contents.overrides = {
      {child, {{}, left}, add_prefab_instance{ref{right}, {parent}}}};
  auto cycle = resolve_prefab(ref{right}, library);
  check(!cycle && cycle.error().reason == conflict::cycle);
}
void structural_overrides(application& app, world& world, const prefab_asset& prefab) {
  using enum sibling_position;
  auto& host = *app.project();
  const object_address parent{{}, root}, added{{}, child}, existing{{}, right};
  auto part = prefab.objects.front().components.front();
  object_graph doc;
  doc.objects = {object(root), object(right)};
  doc.objects.back().parent = parent;
  doc.prefab_instances.push_back({left, asset::ref<prefab_asset>{left}, {parent, 2}});
  prefab_library library;
  library[left].contents.objects = {object(root)};
  doc.overrides = {
      {root, added, add_object{"新增", true, {parent, before, prefab_instance_address{{}, left}}}},
      {child, added, add_component{part}, {root}},
      {component, existing, move_object{parent, after, added}, {root}},
      {left, existing, move_object{parent, after, added}, {component}}};
  auto captured = capture_document(document_kind::scene, doc, *host.reflection());
  check(captured && captured->schemas.contains(weight_type));
  auto saved = persisted(*captured);
  // 来源重导入后根对象换了身份，按实例锚定的位置仍应可重放。
  library[left].contents.objects = {object(child)};
  replay_report report;
  auto scene = resolve_scene(saved.contents, library, &report);
  check(scene && report.size() == 4 && report.back().state == replay_state::already_satisfied);
  auto prepared_scene = prepared::prepare(host, world, *scene);
  auto& data = world.entities();
  check(prepared_scene && prepared_scene->commit(data));
  auto view = prepared_scene->view();
  auto entity = view.find(data, added);
  check(data.children(view.find(data, parent)) ==
        std::vector{entity, view.find(data, existing),
                    view.find(data, object_address{{left}, child})});
  check(data.inspect<weight>(entity, [](auto& v) { check(v.amount == 3); }) && view.unload(data));
  doc.overrides.push_back({right, added, remove_component{part.instance_id}, {child}});
  auto removed = capture_document(document_kind::scene, doc, *host.reflection());
  check(bool(removed));
  auto without = resolve_scene(persisted(*removed).contents, library);
  check(without && without->objects.back().components.empty());
  doc.overrides[0].action =
      add_object{"新增", true, {parent, before, prefab_instance_address{{}, right}}};
  check(!resolve_scene(doc, library, &report) && report.size() == 5 &&
        report[0].reason == conflict::anchor_missing &&
        report[1].state == replay_state::dependency_failed);
  doc.overrides[0].target = existing;
  doc.overrides[1].target = existing;
  // 碰撞后独立操作仍能给原对象安装同一组件，说明失败的依赖链未修改它。
  doc.overrides.push_back({guid::v5(child, "independent"), existing, add_component{part}});
  check(!resolve_scene(doc, library, &report) && report[0].reason == conflict::identity &&
        report[1].state == replay_state::dependency_failed &&
        report.back().state == replay_state::applied);
  doc.overrides = {{root, existing, move_object{parent, before}}};
  auto malformed = capture_document(document_kind::scene, doc, *host.reflection());
  check(!malformed || !encode(*malformed));
  check(!resolve_scene(doc, library, &report) && report.front().reason == conflict::invalid_anchor);
  library[left].contents.overrides = {{root, existing, add_object{"第二根"}}};
  auto invalid_root = resolve_prefab(asset::ref<prefab_asset>{left}, library);
  check(!invalid_root && invalid_root.error().reason == conflict::root_constraint);
  object_graph nested;
  nested.prefab_instances.push_back({right, asset::ref<prefab_asset>{right}, {}});
  library[right].contents.objects = prefab.objects;
  auto& ops = nested.prefab_instances.front().overrides;
  ops = {{root, added, remove_component{part.instance_id}},
         {child, added, add_component{part}, {root}},
         {left, added, move_object{parent, before, added}},
         {right, existing, add_object{"首位", true, {parent, first}}},
         {component, existing, move_object{parent, last}, {right}}};
  auto duplicate = part;
  duplicate.instance_id = left;
  ops.push_back({guid::v5(root, "duplicate"), added, add_component{duplicate}});
  check(!resolve_scene(nested, library, &report) && report.size() == 6 &&
        report[0].reason == conflict::reference &&
        report[1].state == replay_state::dependency_failed &&
        report[2].reason == conflict::invalid_anchor && report[3].state == replay_state::applied &&
        report[4].state == replay_state::applied &&
        report[5].reason == conflict::component_duplicate);
  ops = {ops[3], ops[4]};
  auto reordered = resolve_scene(nested, library);
  check(reordered && reordered->objects.back().address == object_address{{right}, right} &&
        reordered->objects.back().parent == object_address{{right}, root} &&
        reordered->objects.back().order == 1);
}
void edit_instances(application& app, world& world, const prefab_asset& prefab) {
  using ref = asset::ref<prefab_asset>;
  auto& host = *app.project();
  auto& generation = *host.reflection();
  auto base = capture_document(document_kind::prefab, object_graph{prefab.objects}, generation);
  object_graph wrapper;
  wrapper.objects = {object(root)};
  wrapper.prefab_instances = {{left, ref{left}, {object_address{{}, root}, 0}}};
  auto nested = capture_document(document_kind::prefab, wrapper, generation);
  object_graph level;
  const object_address inner{{left, left}, root}, leaf{{left, left}, child}, external{{}, child};
  level.objects = {object(child), object(component)};
  level.objects.front().links[left] = {leaf, component};
  level.objects.back().parent = inner;
  level.prefab_instances = {{left, ref{right}, {{}, 1}}};
  level.prefab_instances.front().overrides = {
      {root, {{left}, root}, bind_reference{left, {{{left}, child}, component}}},
      {child,
       {{left}, root},
       bind_reference{right, {external, {}}, reference_origin::document},
       {root}}};
  level.overrides = {
      {left,
       leaf,
       property_override{component,
                         {caors::property_step{"amount"}},
                         caors::value{std::int64_t{18}},
                         weight_type},
       {child}},
      {right, external,
       move_object{{}, sibling_position::before, prefab_instance_address{{}, left}}}};
  auto scene = capture_document(document_kind::scene, level, generation);
  check(base && nested && scene);
  author_documents docs{{left, *base}, {right, *nested}, {component, persisted(*scene)}};
  // 覆盖新增的内层实例及其兄弟对象在解除、提取后仍按原顺序回放。
  auto dynamic = docs;
  auto& layer = dynamic.at(right).contents;
  layer.prefab_instances.clear();
  layer.overrides = {{root, {{}, left}, add_prefab_instance{ref{left}, {object_address{{}, root}}}},
                     {child,
                      {{}, child},
                      add_object{"extra",
                                 true,
                                 {object_address{{}, root}, sibling_position::after,
                                  prefab_instance_address{{}, left}}},
                      {root}}};
  auto& outer = dynamic.at(component).contents;
  outer = {};
  outer.prefab_instances = {{left, ref{right}, {}}};
  auto promoted = unpack_instance(dynamic, component, left, generation, unpack_mode::keep_nested);
  check(static_cast<bool>(promoted));
  auto promoted_doc = persisted(promoted->documents.at(component));
  auto& adds = promoted_doc.contents.overrides;
  check(adds.size() == 2 && adds.front().target.instance_path.empty() &&
        promoted->remap.at(leaf) == object_address{{adds.front().target.object_id}, child} &&
        adds.back().dependencies == std::vector{adds.front().id});
  auto roundtrip =
      extract_prefab(promoted->documents, component, promoted->remap.at({{left}, root}).object_id,
                     child, right, generation);
  check(static_cast<bool>(roundtrip));
  auto restored = persisted(roundtrip->documents.at(component));
  auto& scoped = restored.contents.prefab_instances.front().overrides;
  check(scoped.size() == 2 && scoped.front().target == adds.front().target &&
        scoped.back().dependencies == std::vector{adds.front().id});
  auto again =
      resolve_scene(restored.contents, {{left, {{}, base->contents}},
                                        {child, {{}, roundtrip->documents.at(child).contents}}});
  check(again && again->objects.size() == 4);
  auto reopened =
      unpack_instance(roundtrip->documents, component, right, generation, unpack_mode::keep_nested);
  check(reopened && reopened->documents.at(component).contents.overrides.size() == 2 &&
        reopened->documents.at(component).contents.overrides.front().id == adds.front().id);
  auto prior = encode(docs.at(component));
  auto refs = scan_author_references(docs.at(component));
  check(std::ranges::any_of(refs,
                            [&](auto& hit) {
                              return hit.role == address_role::link && hit.entry == root &&
                                     hit.address == leaf && hit.component == component;
                            }) &&
        std::ranges::any_of(refs,
                            [&](auto& hit) {
                              return hit.role == address_role::link && hit.entry == child &&
                                     hit.address == external &&
                                     hit.origin == reference_origin::document;
                            }) &&
        std::ranges::any_of(refs, [](auto& hit) {
          return hit.role == address_role::instance_anchor && hit.entry == right;
        }));
  auto copy = duplicate_instance(docs, component, left, right, generation);
  check(copy && copy->remap.at(leaf) == object_address{{right, left}, child});
  auto duplicated = persisted(copy->documents.at(component));
  auto& cloned = duplicated.contents.prefab_instances.back().overrides;
  check(cloned.size() == 2 && cloned.front().id != root &&
        cloned.back().dependencies == std::vector{cloned.front().id} &&
        duplicated.contents.overrides[1].dependencies == std::vector{cloned.back().id});
  auto library = migrate_library({{left, *base}, {right, *nested}}, generation);
  check(bool(library));
  auto result = resolve_scene(duplicated.contents, *library);
  check(bool(result));
  auto pending = prepared::prepare(host, world, *result);
  auto& data = world.entities();
  check(pending && pending->commit(data));
  auto view = pending->view();
  auto copied = view.find(data, copy->remap.at(leaf));
  auto owned = view.bound(data, copy->remap.at(inner), left);
  auto outside = view.bound(data, copy->remap.at(inner), right);
  auto incoming = view.bound(data, external, left);
  check(owned && owned->entity == copied && outside &&
        outside->entity == view.find(data, external) && incoming &&
        incoming->entity == view.find(data, leaf) && incoming->entity != copied &&
        data.inspect<weight>(copied, [](auto& v) { check(v.amount == 18); }) && view.unload(data));
  auto second = unpack_instance(copy->documents, component, right, generation);
  check(bool(second));
  auto rebuilt = resolve_scene(second->documents.at(component).contents, *library);
  check(bool(rebuilt));
  auto sorted = validate(rebuilt->objects, false);
  check(sorted && sorted->roots.size() == 3 &&
        rebuilt->objects[sorted->roots[1]].address == object_address{{left}, root} &&
        rebuilt->objects[sorted->roots[2]].address == second->remap.at({{right}, root}));
  auto collision = duplicate_instance(copy->documents, component, left, right, generation);
  check(!collision && collision.error().reason == conflict::identity);
  auto unpacked = unpack_instance(docs, component, left, generation);
  check(bool(unpacked));
  auto flat = persisted(unpacked->documents.at(component));
  auto mapped = unpacked->remap.at(leaf);
  check(mapped.instance_path.empty() && mapped.object_id != child &&
        flat.contents.prefab_instances.empty() &&
        flat.contents.objects.front().links.at(left).object == mapped &&
        flat.contents.objects[1].parent == unpacked->remap.at(inner));
  for (auto& hit : scan_author_references(flat))
    check(hit.address.instance_path.empty() && hit.role != address_role::instance_anchor);
  auto independent = resolve_scene(flat.contents, {});
  check(independent && independent->objects.size() == 5 && *encode(docs.at(component)) == *prior);
  // 同一模板经过 Variant 和两个放置点，地址变化必须逐个传播。
  auto nested_before = encode(docs.at(right));
  auto consumers = copy->documents;
  auto variant_id = guid::v5(component, "variant");
  auto variant = capture_document(document_kind::prefab, {}, generation, ref{right});
  check(bool(variant));
  consumers.emplace(variant_id, *variant);
  consumers.at(component).contents.prefab_instances.back().source = ref{variant_id};
  auto propagated = unpack_instance(consumers, right, left, generation);
  check(propagated && *encode(docs.at(right)) == *nested_before &&
        *encode(docs.at(component)) == *prior);
  auto& remaps = propagated->dependent_remaps;
  auto new_leaf = propagated->remap.at({{left}, child});
  check(remaps.at(variant_id).at({{left}, child}) == new_leaf &&
        remaps.at(component).at(leaf) == object_address{{left}, new_leaf.object_id} &&
        remaps.at(component).at(copy->remap.at(leaf)) ==
            object_address{{right}, new_leaf.object_id});
  auto migrated = persisted(propagated->documents.at(component));
  check(migrated.contents.objects.front().links.at(left).object == remaps.at(component).at(leaf) &&
        migrated.contents.overrides.front().target == remaps.at(component).at(leaf) &&
        migrated.contents.prefab_instances.front().overrides.front().target ==
            propagated->remap.at({{left}, root}));
  // 提取共享模板中的本地根，两个使用点的内部路径都应增加一层。
  auto lifted = extract_prefab(consumers, right, root, child, right, generation);
  check(lifted &&
        lifted->dependent_remaps.at(component).at(leaf) ==
            object_address{{left, right, left}, child} &&
        lifted->dependent_remaps.at(component).at(copy->remap.at(leaf)) ==
            object_address{{right, right, left}, child});
  // 来源与外层重复使用操作 ID，保留嵌套实例时要为导入的操作重分配身份。
  auto decorated = docs;
  auto& inner_ops = decorated.at(right).contents.prefab_instances.front().overrides;
  inner_ops.push_back(
      {root, {{}, root}, bind_reference{child, {{{}, root}, {}}, reference_origin::document}});
  auto retained = unpack_instance(decorated, component, left, generation, unpack_mode::keep_nested);
  check(bool(retained));
  auto retained_doc = persisted(retained->documents.at(component));
  auto& imported = retained_doc.contents.prefab_instances.front().overrides.front();
  check(imported.id != root && std::get<bind_reference>(imported.action).target.object ==
                                   retained->remap.at({{left}, root}));
  auto kept = unpack_instance(docs, component, left, generation, unpack_mode::keep_nested);
  check(bool(kept));
  auto kept_scene = persisted(kept->documents.at(component));
  auto& instances = kept_scene.contents.prefab_instances;
  check(instances.size() == 1 && instances.front().source.id() == left &&
        kept->remap.at(leaf) == object_address{{instances.front().instance_id}, child});
  auto kept_result = resolve_scene(kept_scene.contents, {{left, {{}, base->contents}}});
  check(kept_result && kept_result->objects.size() == 5);
  auto extracted =
      extract_prefab(kept->documents, component, kept->remap.at({{left}, root}).object_id,
                     variant_id, right, generation);
  check(bool(extracted));
  auto asset = persisted(extracted->documents.at(variant_id));
  auto replacement = persisted(extracted->documents.at(component));
  check(asset.kind == document_kind::prefab && asset.contents.prefab_instances.size() == 1 &&
        replacement.contents.prefab_instances.size() == 1 &&
        replacement.contents.prefab_instances.front().source.id() == variant_id);
  auto final_library = migrate_library({{left, *base}, {variant_id, asset}}, generation);
  check(bool(final_library));
  auto final_scene = resolve_scene(replacement.contents, *final_library);
  check(bool(final_scene));
  auto loaded = prepared::prepare(host, world, *final_scene);
  check(loaded && loaded->commit(data));
  auto final_view = loaded->view();
  auto link = final_view.bound(data, external, left);
  check(link && link->entity == final_view.find(data, extracted->remap.at(kept->remap.at(leaf))) &&
        data.inspect<weight>(link->entity, [](auto& v) { check(v.amount == 18); }) &&
        final_view.unload(data));
  auto duplicate_asset = extract_prefab(docs, component, child, left, right, generation);
  check(!duplicate_asset && duplicate_asset.error().reason == conflict::identity);
  // 外向链接保留在原文档，新模板可独立加载。
  auto outward = extract_prefab(docs, component, child, variant_id, right, generation);
  check(outward && outward->documents.at(variant_id).contents.objects.front().links.empty());
  auto isolated = resolve_prefab(ref{variant_id},
                                 {{variant_id, {{}, outward->documents.at(variant_id).contents}}});
  check(isolated && isolated->objects.size() == 1);
  auto blocked = docs;
  blocked.at(component).contents.prefab_instances.front().overrides.clear();
  blocked.at(component).contents.overrides = {{root, {{left}, left}, remove_prefab_instance{}}};
  blocked.at(component).contents.objects = {object(child)};
  auto unrepresentable = unpack_instance(blocked, right, left, generation);
  check(!unrepresentable && unrepresentable.error().reason == conflict::scope_violation &&
        *encode(blocked.at(right)) == *nested_before);
  auto unavailable = docs;
  unavailable.erase(left);
  check(!unpack_instance(unavailable, component, left, generation) &&
        *encode(unavailable.at(component)) == *prior);
}
void reference_scopes(application& app, world& world, const prefab_asset& prefab) {
  using ref = asset::ref<prefab_asset>;
  auto& host = *app.project();
  // 内层和声明文档都有同名身份。两种基准必须分别命中，不能按查找结果回退。
  object_graph wrapper;
  wrapper.objects.push_back(object(child));
  wrapper.objects.front().components = prefab.objects.front().components;
  wrapper.prefab_instances.push_back({left, ref{left}, {object_address{{}, child}, 0}});
  auto& ops = wrapper.prefab_instances.front().overrides;
  ops.push_back({root,
                 {{}, root},
                 bind_reference{component, {{{}, child}, component}, reference_origin::document}});
  ops.push_back({child, {{}, root}, bind_reference{left, {{{}, child}, component}}});
  auto captured = capture_document(document_kind::prefab, wrapper, *host.reflection());
  check(bool(captured));
  prefab_library library;
  library[left].contents.objects = prefab.objects;
  library[right].contents = persisted(*captured).contents;
  object_graph level;
  level.objects.push_back(object(child));
  level.prefab_instances = {{left, ref{right}, {}}, {right, ref{right}, {}}};
  auto scene = resolve_scene(level, library);
  check(bool(scene));
  auto pending = prepared::prepare(host, world, *scene);
  auto& data = world.entities();
  check(pending && pending->commit(data));
  auto live = pending->view();
  const auto document_ref = std::get<bind_reference>(ops.front().action).object();
  const auto local_ref = std::get<bind_reference>(ops.back().action).object();
  for (auto id : {left, right}) {
    object_address from{{id, left}, root};
    auto outer = live.bound(data, from, component);
    auto inner = live.bound(data, from, left);
    check(outer && inner && outer->component && inner->component &&
          outer->entity == live.find(data, object_address{{id}, child}) &&
          inner->entity == live.find(data, object_address{{id, left}, child}) &&
          outer->entity != inner->entity);
    const std::array document{id};
    const std::array sibling{id == left ? right : left};
    const std::array deeper{id, left, right};
    check(outer && inner && live.resolve(data, from, document, document_ref) == outer->entity &&
          live.resolve(data, from, document, local_ref) == inner->entity &&
          live.resolve(data, from, {}, document_ref) ==
              live.find(data, object_address{{}, child}) &&
          !live.resolve(data, from, sibling, document_ref) &&
          !live.resolve(data, from, sibling, local_ref) &&
          !live.resolve(data, from, deeper, local_ref) &&
          !live.resolve(data, from, document, {reference_origin::document, {{}, root}}) &&
          !live.resolve(data, from, document, {static_cast<reference_origin>(99), {{}, child}}));
  }
  check(live.unload(data));
  check(!live.resolve(data, {{left, left}, root}, {}, document_ref));
  auto& binding = std::get<bind_reference>(ops.front().action);
  binding.target.component_id = {};
  binding.target.object.object_id = root;
  replay_report report;
  auto missing = resolve_scene(wrapper, library, &report);
  check(
      !missing && missing.error().reason == conflict::reference && missing.error().entry == root &&
      report.size() == 2 && report.front().instance_path == std::vector{left} &&
      report.back().state == replay_state::applied && binding.target.object.instance_path.empty());
  binding.target.object.object_id = child;
  binding.origin = static_cast<reference_origin>(99);
  captured->contents = wrapper;
  check(!encode(*captured) && !resolve_scene(wrapper, library));
}
void composition(application& app, world& world, const prefab_asset& prefab) {
  using ref = asset::ref<prefab_asset>;
  auto& host = *app.project();
  auto& data = world.entities();
  prefab_library library;
  library[left].contents.objects = prefab.objects;
  library[right].base = ref{left};
  auto& changes = library[right].contents.overrides;
  auto plan = host.reflection()->plan<weight>();
  const weight new_weight{8};
  auto replacement = plan->capture(caors::meta::make_any_ref(plan->root_type(), new_weight));
  check(bool(replacement));
  changes.push_back({component,
                     {{}, child},
                     property_override{component,
                                       {caors::property_step{"amount"}},
                                       replacement->find_field("amount")->content}});
  object_graph doc;
  doc.prefab_instances = {{left, ref{left}, {}}, {right, ref{right}, {}}};
  auto resolved = resolve_scene(doc, library);
  check(resolved && resolved->objects.size() == 4);
  auto staged = prepared::prepare(host, world, *resolved);
  check(staged && staged->commit(data));
  auto live = staged->view();
  auto old = live.find(data, object_address{{right}, child});
  check(data.inspect<weight>(old, [](auto& v) { check(v.amount == 8); }));
  auto other = live.find(data, object_address{{left}, child});
  check(data.inspect<weight>(other, [](auto& v) { check(v.amount == 3); }));
  auto link = live.bound(data, {{right}, root}, component);
  check(link && link->entity == old && link->component);
  auto back = live.bound(data, {{right}, child}, component);
  check(back && !back->component && back->entity == data.parent(old));
  check(data.remove<weight>(old) && data.install(old, weight{9}) &&
        !live.bound(data, {{right}, root}, component));
  doc.overrides.push_back(
      {root, {{right}, root}, bind_reference{component, {{{left}, child}, component}}});
  auto rebound = resolve_scene(doc, library);
  check(bool(rebound));
  auto update = prepared::prepare_replacement(host, world, *rebound, live);
  auto stale = prepared::prepare_replacement(host, world, *resolved, live);
  check(update && stale && update->commit(data) && !data.alive(old) && !stale->commit(data));
  auto next = update->view();
  auto outer = next.bound(data, {{right}, root}, component);
  check(outer && outer->entity == next.find(data, object_address{{left}, child}) &&
        next.unload(data));
  doc.overrides.push_back({child, {{left}, root}, remove_subtree{}});
  auto dangling = resolve_scene(doc, library);
  check(!dangling && dangling.error().reason == conflict::reference);
  doc.overrides.erase(doc.overrides.begin());
  auto removed = resolve_scene(doc, library);
  check(removed && removed->objects.size() == 2);
  object_graph interleaved;
  interleaved.prefab_instances = {{left, ref{left}, {}}, {right, ref{left}, {}}};
  interleaved.overrides = {
      {root, {{left}, root}, bind_reference{component, {{{right}, child}, component}}}};
  interleaved.prefab_instances.front().overrides = {
      {child, {{}, root}, bind_reference{component, {{{}, child}, component}}, {root}},
      {component, {{}, child}, hierarchy_attachment{object_address{{}, root}, 7}, {child}}};
  replay_report ordered;
  check(!resolve_scene(interleaved, library, &ordered) &&
        ordered.front().state == replay_state::dependency_failed);
  interleaved.override_order = {root, child, component};
  auto captured = capture_document(document_kind::scene, interleaved, *host.reflection());
  check(bool(captured));
  auto replayed = resolve_scene(persisted(*captured).contents, library, &ordered);
  check(replayed && ordered.size() == 3 && ordered[0].entry == root &&
        ordered[1].instance_path == std::vector{left} && ordered[1].state == replay_state::applied);
  auto& objects = replayed->objects;
  auto parent = std::ranges::find(objects, object_address{{left}, root}, &object_record::address);
  auto nested = std::ranges::find(objects, object_address{{left}, child}, &object_record::address);
  check(parent != objects.end() && nested != objects.end() &&
        parent->links.at(component).object == nested->address &&
        nested->parent == parent->address && nested->order == 7);
  interleaved.override_order = {root, component, child};
  check(!resolve_scene(interleaved, library));
  interleaved.override_order = {root, child, right};
  check(!capture_document(document_kind::scene, interleaved, *host.reflection()));
  object_graph mixed{prefab.objects};
  mixed.overrides = {{root, {{}, root}, hierarchy_attachment{object_address{{}, child}, 2}},
                     {child, {{}, root}, remove_subtree{}, {root}},
                     {left, {{}, root}, hierarchy_attachment{{}, 17}},
                     {right, {{}, root}, hierarchy_attachment{{}, 17}, {left}}};
  replay_report report;
  check(!resolve_scene(mixed, {}, &report) && report.size() == 4 &&
        report[0].reason == conflict::hierarchy &&
        report[1].state == replay_state::dependency_failed && report[1].dependency == root &&
        report[2].state == replay_state::applied &&
        report[3].state == replay_state::already_satisfied);
  mixed.overrides[1].id = root;
  check(!resolve_scene(mixed, {}, &report) && report.size() == 4 &&
        report[0].reason == conflict::identity && report[1].reason == conflict::identity);
  changes.front().target.object_id = component;
  auto missing = resolve_prefab(ref{right}, library);
  check(!missing && missing.error().entry == component &&
        library[left].contents.objects == prefab.objects);
  library[left].contents.prefab_instances.push_back({root, ref{right}, {}});
  auto cycle = resolve_prefab(ref{right}, library);
  check(!cycle && cycle.error().reason == conflict::cycle);
  library.erase(left);
  check(!resolve_scene(doc, library));
}
void additive(application& app, world& world, const scene_asset& source) {
  auto& host = *app.project();
  auto& data = world.entities();
  auto& other = host.create_world()->entities();
  auto a = prepared::prepare(host, world, source), b = prepared::prepare(host, world, source);
  check(a && b && !a->commit(other));
  auto first = a->view(), second = b->view();
  check(!first.id() && a->commit(data) && !a->commit(data) && b->commit(data));
  check(first.id() && second.id() && first.id() != second.id());
  object_address x{{left}, child}, y{{right}, child}, base{{}, root};
  auto e = first.find(data, x), f = first.find(data, y);
  check(e && f && e != f && e != second.find(data, x) && !first.find(other, x));
  check(first.resolve(data, x, {}, {reference_origin::local, {{}, child}}) == e);
  check(first.resolve(data, x, {}, {reference_origin::document, y}) == f);
  check(!first.resolve(data, x, {}, {reference_origin::local, y}));
  check(!first.resolve(other, x, {}, {reference_origin::document, y}));
  check(!first.resolve(data, {{left}, {}}, {}, {reference_origin::document, y}));
  auto parent = first.find(data, base);
  check(data.matrix(e) && (*data.matrix(e))[3].x == 6.f);
  check(data.children(parent) == std::vector{data.parent(f), data.parent(e)});
  check(first.authored_roots(data).size() == 2);
  check(data.inspect<object_info>(e,
                                  [](auto& info) { check(!info.enabled && info.name == "节点"); }));
  auto address = component_address{x, component};
  auto stamp = first.find(data, address);
  check(stamp && data.replace(*stamp, weight{4}) &&
        first.find(data, address)->revision != stamp->revision);
  check(data.remove<weight>(e) && data.install(e, weight{5}) && !first.find(data, address));
  auto survivor = second.find(data, x);
  check(!first.unload(other) && first.unload(data) && !first.unload(data) && !data.alive(e) &&
        data.alive(survivor));
  check(data.inspect<weight>(survivor, [](const weight& v) { check(v.amount == 3); }));
  auto invalid = source;
  invalid.objects.back().components.push_back({left, caors::stable_type_id{right}, {}});
  check(!prepared::prepare(host, world, invalid) && data.alive(survivor));
  auto cancelled = prepared::prepare_replacement(host, world, source, second);
  check(cancelled && cancelled->submit() == ecs::admission::accepted &&
        cancelled->submit() == ecs::admission::empty);
  check(cancelled->view().cancel() && app.tick(0ms) && !cancelled->view().id());
  auto broken = source;
  auto plan = host.reflection()->plan<caors::transform>();
  caors::transform pose;
  pose.rotation = {0, 0, 0, 0};
  auto bad = plan->capture(caors::meta::make_any_ref(plan->root_type(), pose));
  check(bool(bad));
  broken.objects.back().components.front().data = *bad;
  auto rollback = prepared::prepare_replacement(host, world, broken, second);
  check(rollback && !rollback->commit(data) &&
        rollback->view().status() == ecs::outcome::rejected && data.alive(survivor));
  pose = caors::transform{};
  pose.scale.x = 1e30f;
  auto huge = plan->capture(caors::meta::make_any_ref(plan->root_type(), pose));
  check(bool(huge));
  broken.objects.front().components.front().data = *huge;
  broken.objects.back().components.front().data = *huge;
  auto overflow = prepared::prepare_replacement(host, world, broken, second);
  check(overflow && !overflow->commit(data) &&
        overflow->view().status() == ecs::outcome::rejected && data.alive(survivor));
  check(data.transfer(survivor, left) && !second.find(data, x));
  check(second.unload(data) && data.alive(survivor) && data.destroy_group(left));
}
caors::task<bool> observe_stop(activity access) { co_return access.token().stop_requested(); }
instance replace_loaded(application& app, world& world, const instance& old) {
  auto& host = *app.project();
  auto& data = world.entities();
  auto source = asset::ref<scene_asset>{left};
  auto original = old.find(data, object_address{{}, root});
  check(!prepared::replace_async(host, *host.create_world(), source, old));
  auto prepare = [&](guid id) {
    auto request = prepared::replace_async(host, world, asset::ref<scene_asset>{id}, old);
    check(bool(request));
    for (int i = 0; i < 16 && !request->ready(); ++i)
      app.poll();
    check(request->ready() && data.alive(original) && dependent::live == 1);
    return std::move(*request).get();
  };
  auto failed = prepare(root);
  check(!failed && failed.error() == failure::component);
  auto cancelled = prepare(left);
  check(cancelled && cancelled->cancel() && app.tick(0ms) && data.alive(original));
  auto busy = prepare(left);
  auto visitor = old.admit(data);
  check(busy && visitor && app.tick(0ms) && busy->status() == ecs::outcome::rejected &&
        !visitor->token().stop_requested() && data.alive(original));
  visitor.reset();
  auto next = prepare(left);
  auto stale = prepare(left);
  check(next && stale && !next->id() && app.tick(0ms));
  check(next->id() && stale->status() == ecs::outcome::rejected && !data.alive(original) &&
        next->find(data, object_address{{}, root}) && dependent::live == 1);
  return *next;
}

void loading(application& app, world& world, const scene_asset& scene, const prefab_asset& prefab) {
  auto& host = *app.project();
  auto dynamic = scene;
  auto part = prefab.objects.front().components.front();
  part.type = dependent_type;
  dynamic.objects.front().components.push_back(part);
  check(!prepared::prepare(host, world, dynamic));
  auto text = ser::json::encode(*encode(dynamic));
  auto binary = ser::messagepack::encode(*encode(prefab));
  check(text && binary);
  auto json = std::as_bytes(std::span{text->data(), text->size()});
  auto plan = host.reflection()->plan<weight>();
  const weight missing{4};
  auto bad = plan->capture(caors::meta::make_any_ref(plan->root_type(), missing));
  check(bool(bad));
  dynamic.objects.front().components.back().data = *bad;
  auto invalid = ser::json::encode(*encode(dynamic));
  check(bool(invalid));
  auto broken = std::as_bytes(std::span{invalid->data(), invalid->size()});
  auto files = vfs::memory(app.storage(), {{"bad", io::bytes::copy(broken)},
                                           {"level", io::bytes::copy(json)},
                                           {"unit", io::bytes::copy(binary->view())}});
  check(files && host.files().mount("res://", 0, *files));
  check(bool(host.assets().set_source(left, {scene_asset::type, 1, "res://level", json.size()})));
  check(
      bool(host.assets().set_source(right, {prefab_asset::type, 1, "res://unit",
                                            binary->view().size(), asset::encoding::messagepack})));
  auto first = prepared::instantiate_async(host, world, asset::ref<scene_asset>{left});
  auto second = prepared::instantiate_async(host, world, asset::ref<prefab_asset>{right});
  check(first && second);
  for (int i = 0; i < 16; ++i)
    app.poll();
  check(first->ready() && second->ready());
  check(host.assets().resident_bytes() ==
        sizeof(scene_asset) + sizeof(prefab_asset) + json.size() + binary->view().size());
  auto loaded = std::move(*first).get(), unit = std::move(*second).get();
  check(loaded && unit && !loaded->id() && !unit->id());
  check(app.tick(0ms) && loaded->id() && unit->id());
  check(loaded->authored_roots(world.entities()).size() == 2 &&
        unit->authored_roots(world.entities()).size() == 1);
  auto& data = world.entities();
  check(dependent::live == 1 && loaded->find(data, component_address{{{}, root}, component}));
  check(bool(host.assets().set_source(root, {scene_asset::type, 1, "res://bad", broken.size()})));
  *loaded = replace_loaded(app, world, *loaded);
  const auto retained = host.assets().resident_bytes();
  check(host.assets().evict(right) && host.assets().resident_bytes() == retained);
  auto replace = prepared::prepare_replacement(host, world, prefab, *loaded);
  auto job = loaded->admit(data);
  check(job && replace && !replace->commit(data) && !job->token().stop_requested());
  auto entity = loaded->find(data, object_address{{}, root});
  check(data.inspect<dependent>(entity, [&](const dependent&) {
    check(loaded->try_unload(data) == unload_status::invalid);
  }));
  check(!job->token().stop_requested() && loaded->admit(data));
  auto observer = world.spawn(observe_stop(*job));
  check(bool(observer));
  auto copy = *loaded;
  check(copy.try_unload(data) == unload_status::draining && job->token().stop_requested() &&
        !loaded->admit(data) && dependent::live == 1);
  job.reset();
  check(copy.try_unload(data) == unload_status::draining);
  app.poll();
  check(observer->ready() && std::move(*observer).get());
  check(loaded->unload(data) && dependent::live == 0 && !copy.admit(data) && unit->unload(data));
  check(host.assets().resident_bytes() == retained - sizeof(prefab_asset) - binary->view().size());
  auto denied = prepared::instantiate_async(host, world, asset::ref<scene_asset>{root});
  check(bool(denied));
  for (int i = 0; i < 16 && !denied->ready(); ++i)
    app.poll();
  check(denied->ready());
  auto failed = std::move(*denied).get();
  check(!failed && failed.error() == failure::component && app.tick(0ms) && dependent::live == 0);

  // 旧实例在异步准备完成前独立卸载，迟到的替换不得退化为新增。
  auto temporary = prepared::prepare(host, world, prefab);
  check(temporary && temporary->commit(data));
  auto late =
      prepared::replace_async(host, world, asset::ref<prefab_asset>{right}, temporary->view());
  check(late && temporary->view().unload(data));
  for (int i = 0; i < 16 && !late->ready(); ++i)
    app.poll();
  check(late->ready());
  auto orphan = std::move(*late).get();
  check(orphan && app.tick(0ms) && orphan->status() == ecs::outcome::rejected && !orphan->id());
}
}
int main() {
  application app;
  check(app.start(register_types) == start_result::ready);
  auto& host = *app.project();
  auto& world = *host.create_world();
  auto plan = host.reflection()->plan<weight>();
  const weight data{3};
  auto value = plan->capture(caors::meta::make_any_ref(plan->root_type(), data));
  check(bool(value));
  prefab_asset prefab{{object(child), object(root)}};
  prefab.objects.front().parent = object_address{{}, root};
  prefab.objects.front().enabled = false;
  prefab.objects.front().components.push_back({component, weight_type, *value});
  auto transform_plan = host.reflection()->plan<caors::transform>();
  check(bool(transform_plan));
  caors::transform tr;
  tr.translation.x = 3.f;
  auto transform_value =
      transform_plan->capture(caors::meta::make_any_ref(transform_plan->root_type(), tr));
  check(bool(transform_value));
  prefab.objects.back().components.push_back(
      {right, transform_plan->root_type().stable_id(), *transform_value});
  prefab.objects.back().links[component] = {{{}, child}, component};
  prefab.objects.front().links[component] = {{{}, root}, {}};
  structural(prefab);
  sequence_overrides(app, world);
  reused_instance(*host.reflection(), prefab);
  replay_budget();
  inspect_properties(*host.reflection(), prefab);
  scan_graph(*host.reflection(), prefab);
  history(app, world, prefab);
  instance_overrides(app, world, prefab);
  structural_overrides(app, world, prefab);
  edit_instances(app, world, prefab);
  reference_scopes(app, world, prefab);
  composition(app, world, prefab);
  scene_asset source{{object(root), object(child)}};
  source.objects.front().components = prefab.objects.back().components;
  check(append_prefab(source.objects, prefab, left, object_address{{}, root}, 4));
  check(append_prefab(source.objects, prefab, right, object_address{{}, root}, 1));
  check(!append_prefab(source.objects, prefab, right) && source.objects.size() == 6);
  roundtrip(host, prefab, source);
  additive(app, world, source);
  loading(app, world, source, prefab);
  auto pending = prepared::prepare(host, world, prefab);
  check(pending && pending->submit() == ecs::admission::accepted);
  app.request_stop();
  app.poll();
  check(pending->view().status() == ecs::outcome::cancelled && !pending->view().id());
}
