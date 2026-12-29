// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include <caors/platform/detection.h>
#include <caors/serialization/data_schema.h>
#include <gneiss/application/application.h>
#include <gneiss/function/ecs/component.h>
#include <gneiss/function/ecs/scheduler.h>
#include <gneiss/function/transform/hierarchy.h>
#include <iostream>
#include <limits>
#include <source_location>
namespace {
using namespace gneiss;
using namespace gneiss::ecs;
using namespace std::chrono_literals;
void check(bool ok, std::source_location loc = std::source_location::current()) {
  if (!ok) {
    std::cerr << "ECS 检查失败，行号 " << loc.line() << std::endl;
    std::abort();
  }
}
template <typename T>
concept creates_entities = requires(T& api) { api.create(); };
template <typename T>
concept configures_systems = requires(T& api) { api.template provide<int>(); };
static_assert(creates_entities<entity_store> && !creates_entities<scheduler>);
static_assert(configures_systems<scheduler> && !configures_systems<entity_store>);
struct fixture {
  application app;
  world* active{};
  entity_store& open() {
    check(app.start() == start_result::ready);
    active = app.project()->create_world();
    return active->entities();
  }
  ~fixture() {
    app.request_stop();
    app.poll();
  }
};
struct number {
  int value;
};
// 用不可移动的运行组件模拟可补偿的领域注册。日志与实例均为测试夹具。
struct voice {
  static inline std::vector<int> changes;
  static inline ticket cancel_on_activate;
  int gain;
  int cursor = 51;
  int registration{};
  explicit voice(number d) : gain(d.value) {}
  voice(const voice&) = delete;
  voice& operator=(const voice&) = delete;
};
}
namespace gneiss::ecs {
template <> struct component_traits<voice> {
  using description = number;
  static constexpr bool atomic_update = true, isolated_activation = true;
  static bool validate(const number& d) { return d.value > 0; }
  static number capture(const voice& v) { return {v.gain}; }
  static bool activate(voice& v) {
    v.registration = v.gain;
    voice::changes.push_back(v.registration);
    if (v.gain == 5)
      check(voice::cancel_on_activate.cancel());
    return v.gain != 9;
  }
  static void deactivate(voice& v) noexcept {
    voice::changes.push_back(-v.registration);
    v.registration = 0;
  }
  static std::optional<std::unique_ptr<int>> prepare_update(const voice&, const number& d) {
    if (d.value == 13)
      return {};
    return std::make_unique<int>(d.value);
  }
  static void commit_update(voice& v, std::unique_ptr<int>&& gain) noexcept { v.gain = *gain; }
};
}
namespace {
struct pinned {
  int& count;
  explicit pinned(int& live) : count(live) { ++count; }
  pinned(const pinned&) = delete;
  pinned& operator=(const pinned&) = delete;
  ~pinned() { --count; }
};
constexpr auto number_id = caors::stable_type_id::literal("ba3e544e-9e7b-4f97-9fe9-1ef521d704b7");
bool register_number(caors::meta::registry_builder& builder) {
  namespace ser = caors::serialization;
  if (builder.type<voice>(caors::stable_type_id::literal("05108284-2b49-446d-afe3-dabef68e5e7a"))
          .capability<component>(
              {component_adapter::describe<voice>(component_role::authoring, true)})
          .commit()
          .failed())
    return false;
  return !builder.type<number>(number_id)
              .property<&number::value>("value")(ser::field{})
              .capability<component>(
                  {component_adapter::describe<number>(component_role::authoring, true)})
              .metadata(ser::record{})
              .commit()
              .failed();
}
void detached_schema() {
  namespace ser = caors::serialization;
  auto generation = build_generation(register_number);
  check(bool(generation));
  auto* voice_entry = generation->components.find(caors::type_id_of<voice>());
  // voice 与 number 共用描述。离线文档只需保留描述图，无需保活原生注册代。
  check(voice_entry && voice_entry->description.stable_id() == number_id &&
        !generation->description_schemas.contains(voice_entry->type.stable_id()));
  auto snapshot = generation->description_schemas.at(number_id);
  std::weak_ptr<const reflection_generation> owner = generation;
  generation.reset();
  check(owner.expired());
  auto encoded = ser::encode_schema(snapshot);
  check(bool(encoded));
  auto restored = ser::decode_schema(*encoded);
  check(bool(restored));
  auto again = ser::encode_schema(*restored);
  check(again && *again == *encoded);
}
void reflected() {
  fixture f;
  check(f.app.start(register_number) == start_result::ready);
  auto current = f.app.project()->reflection();
  auto other = build_generation(register_number);
  auto* entry = current->components.find(number_id);
  check(other && entry && entry->ops.persistent() && current->plan<number>());
  auto& s = f.app.project()->create_world()->entities();
  command_buffer batch;
  transaction create;
  const number initial{7};
  auto* foreign = other->components.find(number_id);
  auto* different = current->components.find(caors::type_id_of<voice>());
  auto part = component_adapter::prepare<number>(*entry, initial);
  check(foreign && different && part && !component_adapter::prepare<voice>(*entry, initial));
  transaction wrong_generation, wrong_type, once, again;
  check(!component_adapter::install_prepared(*foreign, wrong_generation, wrong_generation.create(),
                                             std::move(*part)));
  check(!component_adapter::install_prepared(*different, wrong_type, wrong_type.create(),
                                             std::move(*part)));
  check(component_adapter::install_prepared(*entry, once, once.create(), std::move(*part)));
  check(!component_adapter::install_prepared(*entry, again, again.create(), std::move(*part)));
  auto installed = batch.submit(std::move(once));
  auto reused = batch.submit(std::move(again));
  check(s.commit(batch) && installed.status() == outcome::committed && installed.installed(0) &&
        reused.status() == outcome::rejected && s.destroy(installed.created()));
  check(component_adapter::install(*entry, create, create.create(),
                                   caors::meta::make_any_ref(entry->type, initial)));
  auto result = batch.submit(std::move(create));
  check(s.commit(batch));
  auto id = result.created();
  auto invalid = *entry;
  invalid.ops = {};
  check(!component_adapter::version(invalid, s, id));
  auto expected = component_adapter::version(*entry, s, id);
  check(bool(expected));
  transaction bad;
  check(!component_adapter::update(
      *entry, bad, *expected,
      caors::meta::make_any_ref(other->registry.resolve<number>(), initial)));
  auto rejected = batch.submit(std::move(bad));
  transaction update;
  const number next{10};
  check(component_adapter::update(*entry, update, *expected,
                                  caors::meta::make_any_ref(entry->type, next)));
  auto changed = batch.submit(std::move(update));
  check(s.commit(batch) && rejected.status() == outcome::rejected &&
        changed.status() == outcome::committed);
  check(component_adapter::inspect(*entry, s, id, [](caors::meta::const_any_ref ref) {
    check(ref.try_cast<number>()->value == 10);
  }));
  transaction remove;
  check(component_adapter::remove(*entry, remove, *component_adapter::version(*entry, s, id)));
  auto gone = batch.submit(std::move(remove));
  check(s.commit(batch) && gone.status() == outcome::committed && !s.version<number>(id));
}
struct listen {
  std::vector<int>& values;
  void update(reader<int> incoming) {
    incoming.each([&](int n) { values.push_back(n); });
  }
};
void lifecycle() {
  voice::changes.clear();
  voice::changes.reserve(32);
  std::vector<int> seen;
  fixture f;
  check(f.app.start(register_number) == start_result::ready);
  auto generation = f.app.project()->reflection();
  auto* entry = generation->components.find(caors::type_id_of<voice>());
  check(entry && entry->description.same_context_type(generation->registry.resolve<number>()));
  auto& owner = *f.app.project()->create_world();
  auto& data = owner.entities();
  check(owner.systems().add<listen>({}, seen));
  command_buffer commands;
  auto install = [&](transaction& tx, int n) {
    const number d{n};
    return component_adapter::install(*entry, tx, tx.create(),
                                      caors::meta::make_any_ref(entry->description, d));
  };
  transaction rejected;
  check(!install(rejected, -1));
  auto invalid = commands.submit(std::move(rejected));
  transaction create;
  check(install(create, 1));
  create.emit(11);
  auto first = commands.submit(std::move(create));
  check(data.commit(commands) && invalid.status() == outcome::rejected &&
        first.status() == outcome::committed);
  auto id = first.created();
  auto current = *data.version<voice>(id);
  auto change = [&](transaction& tx, int n) {
    const number d{n};
    return component_adapter::update(*entry, tx, current,
                                     caors::meta::make_any_ref(entry->description, d));
  };
  transaction refused;
  check(change(refused, 13) && install(refused, 6));
  refused.emit(13);
  auto failed_prepare = commands.submit(std::move(refused));
  transaction failed;
  check(change(failed, 7) && install(failed, 2) && install(failed, 3) && install(failed, 9));
  failed.emit(999);
  auto failed_activation = commands.submit(std::move(failed));
  check(data.commit(commands) && failed_prepare.status() == outcome::rejected &&
        failed_activation.status() == outcome::rejected);
  check(!failed_activation.created() && data.version<voice>(id) == current);
  check(voice::changes == std::vector<int>{1, 2, 3, 9, -9, -3, -2});
  transaction update;
  check(change(update, 8));
  update.emit(12);
  auto updated = commands.submit(std::move(update));
  check(data.requests().submit(std::move(commands)) == admission::accepted);
  check(f.app.tick(0ms) && seen.empty() && updated.status() == outcome::committed);
  check(data.version<voice>(id)->instance == current.instance &&
        data.version<voice>(id)->revision == current.revision + 1);
  check(data.inspect<voice>(
      id, [](const voice& v) { check(v.cursor == 51 && v.gain == 8 && v.registration == 1); }));
  check(component_adapter::capture(*entry, data, id, [](caors::meta::const_any_ref v) {
    check(v.try_cast<number>()->value == 8);
  }));
  check(f.app.tick(0ms) && seen == std::vector<int>{11, 12});
  check(f.app.tick(0ms) && seen.size() == 2);
  transaction cancel;
  check(install(cancel, 5));
  cancel.emit(99);
  voice::cancel_on_activate = commands.submit(std::move(cancel));
  check(data.commit(commands) && voice::cancel_on_activate.status() == outcome::cancelled);
  check(f.app.tick(0ms) && f.app.tick(0ms) && seen.size() == 2);
  check(data.remove<voice>(id) && voice::changes.back() == -1);
  transaction last;
  check(install(last, 4));
  auto remaining = commands.submit(std::move(last));
  check(data.commit(commands) && remaining.status() == outcome::committed);
  f.app.request_stop();
  f.app.poll();
  check(voice::changes == std::vector<int>{1, 2, 3, 9, -9, -3, -2, 5, -5, -1, 4, -4});
}
struct fail_update {
  bool update() { return false; }
};
void publication_failure() {
  fixture f;
  auto& state = f.open();
  command_buffer commands;
  transaction tx;
  (void)tx.create();
  auto payload = std::make_shared<int>(1);
  tx.emit(payload);
  tx.emit(1);
  auto committed = commands.submit(std::move(tx));
  check(state.commit(commands) && committed.status() == outcome::committed &&
        payload.use_count() == 2);
  check(f.active->systems().add<fail_update>() && !f.app.tick(0ms));
  check(f.active->systems().unpublished_events() == 2 && payload.use_count() == 1 &&
        committed.status() == outcome::committed && state.alive(committed.created()));
}
void post_commit_failure() {
  fixture f;
  auto& state = f.open();
  transaction tx;
  auto parent = tx.create(), child = tx.create();
  caors::transform scale;
  scale.scale.x = std::numeric_limits<float>::max();
  check(tx.install(parent, scale) && tx.install(child, scale) && tx.parent(child, parent));
  tx.emit(5);
  command_buffer commands;
  auto created = commands.submit(std::move(tx));
  check(state.requests().submit(std::move(commands)) == admission::accepted);
  check(!f.app.tick(0ms) && f.active->systems().last_failure() == failure::transform);
  check(f.active->systems().unpublished_events() == 1 && created.status() == outcome::committed &&
        state.alive(created.created(1)));
}
void lifetime() {
  int live = 0;
  fixture f;
  auto& s = f.open();
  auto& other = f.app.project()->create_world()->entities();
  auto first = s.create(), foreign = other.create();
  check(s.alive(first) && !other.alive(first) && !s.destroy(foreign) && !s.alive({}));
  auto id = first;
  for (int i = 0; i < 4100; ++i) {
    check(s.destroy(id));
    id = s.create();
    check(s.alive(id) && !s.alive(first));
  }
  check(s.emplace<pinned>(id, live) && !s.emplace<pinned>(id, live) && live == 1);
  check(s.remove<pinned>(id) && live == 0 && s.emplace<pinned>(id, live));
  auto ref = std::make_shared<int>(1);
  using ptr = decltype(ref);
  check(s.install(id, ref) && ref.use_count() == 2);
  auto old = *s.version<ptr>(id);
  check(s.remove<ptr>(id) && ref.use_count() == 1 && s.install(id, ref));
  // 被拒绝的按值参数可能活到整个表达式结束，之后再核对组件释放的引用。
  check(!s.replace(old, ref));
  check(s.destroy(id) && live == 0 && ref.use_count() == 1);
  transaction tx;
  auto root = tx.create(), child = tx.create();
  check(tx.parent(child, root) && tx.install(child, number{4}));
  command_buffer cmds;
  auto result = cmds.submit(std::move(tx));
  transaction bad;
  auto a = bad.create(), b = bad.create();
  check(bad.install(a, ref) && bad.parent(a, b) && bad.parent(b, a));
  auto rejected = cmds.submit(std::move(bad));
  transaction mixed;
  check(!mixed.install(root, number{5}));
  auto invalid = cmds.submit(std::move(mixed));
  auto stale = cmds.destroy(first);
  id = s.create();
  auto cancelled = cmds.destroy(id);
  check(cancelled.cancel() && !cancelled.cancel());
  auto later = cmds.install(id, number{2});
  check(!result.created() && s.commit(cmds));
  check(s.alive(id) && cancelled.status() == outcome::cancelled &&
        later.status() == outcome::committed && !later.cancel());
  check(result.status() == outcome::committed && s.parent(result.created(1)) == result.created());
  check(rejected.status() == outcome::rejected && !rejected.created() && ref.use_count() == 1);
  check(stale.status() == outcome::rejected && invalid.status() == outcome::rejected);
  check(!s.destroy(result.created()) && s.destroy(result.created(), true) &&
        !s.alive(result.created(1)));
}
void changes_after_commit() {
  fixture f;
  auto& data = f.open();
  using kind = change_record::kind;
  auto changes = data.observe_changes(16);
  check(changes && !data.observe_changes(1));
  transaction bad;
  auto child = bad.create();
  check(bad.install(child, number{2}) && bad.install(child, number{3}));
  command_buffer commands;
  auto failed = commands.submit(std::move(bad));
  check(data.commit(commands) && failed.status() == outcome::rejected &&
        changes->records().empty());
  transaction tx;
  auto parent = tx.create(), leaf = tx.create();
  check(tx.parent(leaf, parent) && tx.install(leaf, number{1}));
  auto created = commands.submit(std::move(tx));
  check(data.commit(commands) && created.status() == outcome::committed);
  auto id = created.created(1);
  auto records = changes->records();
  check(records.size() == 5 && records[0].action == kind::create && records[1].entity == id &&
        records[2].action == kind::install && records[2].component == typeid(number) &&
        records[3].entity == created.created() && records[4].entity == id &&
        records[4].action == kind::pose);
  changes->clear();
  auto prior = *data.version<number>(id);
  transaction remove;
  check(remove.remove<number>(prior));
  auto gone = commands.submit(std::move(remove));
  check(data.commit(commands) && gone.status() == outcome::committed &&
        data.install(id, number{7}));
  check(data.version<number>(id)->instance != prior.instance && data.destroy(id));
  records = changes->records();
  check(records.size() == 3 && records[0].action == kind::remove &&
        records[1].action == kind::install && records[2].action == kind::destroy);
  changes.reset();
  auto tiny = data.observe_changes(1);
  auto more = data.create();
  check(tiny && more && data.install(more, number{2}) && tiny->overflowed());
  tiny->clear();
  check(!tiny->overflowed() && tiny->records().empty());
}
void check_hierarchy() {
  fixture f;
  auto& s = f.open();
  auto p = s.create(), c = s.create(), d = s.create();
  auto scene = caors::guid::literal("ce35e20a-403d-4421-aa04-0183534c024a");
  auto foreign = s.create(scene);
  caors::transform t;
  t.translation.x = 3;
  check(s.install(p, t) && s.reparent(c, p) && s.reparent(d, c) && !s.reparent(p, d) &&
        !s.reparent(c, foreign));
  check(!hierarchy::read(s, d) && !hierarchy::read(s, {}));
  check(!s.matrix(d) && s.propagate() && (*s.matrix(d))[3].x == 3);
  auto snapshot = hierarchy::read(s, c);
  check(snapshot && snapshot->parent() == p && snapshot->children().size() == 1 &&
        snapshot->children().front() == d && snapshot->matrix()[3].x == 3 &&
        snapshot->pose_revision() == s.pose_revision(c));
  check(s.inspect<local_transform>(p, [&](const auto&) { check(!hierarchy::read(s, c)); }));
  auto revision = s.pose_revision(d);
  check(s.propagate() && s.pose_revision(d) == revision);
  check(s.reparent(c, {}, reparent_mode::world) && s.propagate() && (*s.matrix(d))[3].x == 3);
  check(snapshot->parent() == p && !hierarchy::read(s, c)->parent());
  t.scale.x = 0;
  check(s.replace(*s.version<caors::transform>(p), t) && !s.reparent(c, p, reparent_mode::world) &&
        !s.parent(c));
  t.scale.x = 2;
  check(s.replace(*s.version<caors::transform>(p), t));
  caors::transform angled;
  angled.rotation = glm::angleAxis(.7f, caors::vec3{0, 0, 1});
  check(s.install(d, angled) && !s.reparent(d, p, reparent_mode::world) && s.parent(d) == c);
  check(s.transfer(c, scene, foreign) && s.group(d) == scene &&
        s.children(foreign) == std::vector{c});
}
struct config {
  int step;
};
struct increment {
  std::atomic_bool& worker;
  std::thread::id game;
  void update(query<number> q, resource<const config> cfg, writer<int> out,
              command_buffer& buffer) const {
    if (std::this_thread::get_id() != game)
      worker = true;
    cfg.use([&](auto& data) {
      q.each([&](entity_id id, number& n) {
        n.value += data.step;
        check(out.send(n.value));
        buffer.install(id, n.value);
      });
    });
  }
};
struct observe {
  std::vector<int>& events;
  std::optional<query<const number>>& escaped;
  entity_store& state;
  bool update(query<const number> q, reader<int> input, service<int> counter) {
    escaped = q;
    input.each([&](int value) { events.push_back(value); });
    return q.each([&](entity_id id, const number& n) {
      check(!state.destroy(id) && !state.create() && n.value >= 10);
      counter.use([](int& count) { ++count; });
    });
  }
};
struct fixed_count {
  int& count;
  void update(frame_time time) {
    check(time.stage == phase::fixed && time.tick == std::uint64_t(++count));
  }
};
std::vector<int> schedule(bool parallel) {
  int count = 0, steps = 0;
  std::vector<int> events;
  std::optional<query<const number>> escaped;
  std::atomic_bool worker{};
  fixture f;
  auto& s = f.open();
  auto pool = std::make_shared<workers>(parallel ? 2 : 0);
  check(f.active->systems().use_workers(pool) && f.active->systems().attach(count) &&
        f.active->systems().provide<config>(10));
  auto id = s.create();
  check(s.install(id, number{0}));
  for (int i = 1; i < 64; ++i)
    check(s.install(s.create(), number{i}));
  auto old = *s.version<number>(id);
  auto changes = s.observe_changes(256);
  check(f.active->systems().add<observe>({}, events, escaped, s));
  check(f.active->systems().add<increment>({phase::update, affinity::worker, false, 4}, worker,
                                           std::this_thread::get_id()));
  check(f.active->systems().after<observe, increment>() &&
        f.active->systems().add<fixed_count>({phase::fixed}, steps) &&
        !f.active->systems().add<fixed_count>({}, steps));
  f.app.poll();
  check(count == 0);
  check(f.app.tick(20ms) && count == 64 && steps == 1 && events.empty());
  check(changes && !changes->overflowed());
  std::vector<entity_id> written, installed;
  for (const auto& item : changes->records()) {
    if (item.action == change_record::kind::write && item.component == typeid(number))
      written.push_back(item.entity);
    if (item.action == change_record::kind::install && item.component == typeid(int))
      installed.push_back(item.entity);
  }
  check(written.size() == 64 && written == installed);
  check(!escaped->each([](entity_id, const number&) {}));
  check(!s.replace(old, number{1}) && s.inspect<int>(id, [](int n) { check(n == 10); }));
  check(f.app.tick(20ms) && count == 128 && steps == 2 && events.size() == 64);
  check(worker == pool->enabled());
#if !CAORS_PLATFORM_WEB
  check(!parallel || worker);
#endif
  return events;
}
template <class C>
concept can_write = requires(C c) { c.template view<number>(); };
static_assert(!can_write<system_context<const number>>);
static_assert(can_write<system_context<number>>);
struct read_context {
  entity_id target;
  std::optional<entity_ref<const number>>& borrowed;
  bool update(system_context<number> ctx) {
    borrowed = ctx.entity<const number>(target);
    return borrowed && borrowed->visit([](entity_id, const number& n) { check(n.value == 7); });
  }
};
struct need_resource {
  bool update(resource<int>) { return false; }
};
struct invalid_pose {
  void update(query<caors::transform> poses) {
    poses.each([](entity_id, caors::transform& t) { t.rotation = {0, 0, 0, 0}; });
  }
};
void authorization() {
  std::optional<entity_ref<const number>> borrowed;
  fixture f;
  auto& s = f.open();
  auto id = s.create();
  check(s.install(id, number{7}) && f.active->systems().add<read_context>({}, id, borrowed) &&
        f.app.tick(0ms));
  check(!borrowed->visit([](entity_id, const number&) {}));
  check(s.install(id, caors::transform{}) && f.active->systems().add<invalid_pose>() &&
        !f.app.tick(0ms));
  check(s.inspect<caors::transform>(id, [](auto& pose) { check(pose.rotation.w == 1); }));
  fixture missing;
  missing.open();
  check(missing.active->systems().add<need_resource>() && !missing.app.tick(1ms) &&
        missing.active->systems().last_failure() == failure::missing_binding);
}
struct follower {
  int& calls;
  void update() { ++calls; }
  void shutdown() noexcept { --calls; }
};
struct failed_shard {
  std::atomic_int& ended;
  std::vector<ticket>& tickets;
  bool update(query<const number> q, command_buffer& commands) const {
    bool ok = true;
    q.each([&](entity_id id, const number& n) {
      tickets[n.value] = commands.destroy(id);
      if (n.value == 3)
        ok = false;
    });
    ++ended;
    return ok;
  }
};
void drain() {
  std::atomic_int ended{};
  std::vector<ticket> tickets(8);
  int calls = 0, other_steps = 0;
  fixture f;
  check(f.app.start() == start_result::ready);
  auto* world = f.app.project()->create_world();
  auto& s = world->entities();
  auto* other = f.app.project()->create_world();
  check(other->systems().add<fixed_count>({phase::fixed}, other_steps));
  check(world->systems().use_workers(std::make_shared<workers>(2)) &&
        world->systems().add<failed_shard>({phase::update, affinity::worker, false, 1}, ended,
                                           tickets));
  check(world->systems().add<follower>({}, calls) &&
        world->systems().after<follower, failed_shard>());
  check(f.app.tick(1ms) && calls == 1 && ended == 0);
  for (int i = 0; i < 8; ++i)
    check(s.install(s.create(), number{i}));
  auto waiting = world->next_frame();
  check(waiting && !waiting->ready());
  check(!f.app.tick(20ms) && calls == 1 && ended == 8 && other_steps == 1);
  check(world->faulted() && waiting->ready() && !world->next_frame());
  for (auto& result : tickets)
    check(result.status() == outcome::cancelled);
  check(!f.app.tick(20ms) && calls == 1 && ended == 8 && other_steps == 2);
}
struct reject {
  ticket& result;
  bool update(command_buffer& buffer, query<number> q) {
    q.each([&](entity_id id, number& n) {
      ++n.value;
      result = buffer.destroy(id);
    });
    return false;
  }
};

struct produce {
  entity_id id;
  ticket& local;
  std::vector<int>& seen;
  void update(command_buffer& buffer, reader<int> events) {
    if (local.status() == outcome::cancelled)
      local = buffer.install(id, number{41});
    events.each([&](int i) { seen.push_back(i); });
  }
};
struct cancel_install {
  std::shared_ptr<int> held;
  cancel_install(std::shared_ptr<ticket> request, std::shared_ptr<int> ref) : held(std::move(ref)) {
    check(request->cancel());
  }
  cancel_install(const cancel_install&) = delete;
  cancel_install& operator=(const cancel_install&) = delete;
};
void stop_during_inspect() {
  int live = 0;
  fixture f;
  check(f.app.start() == start_result::ready);
  auto& world = *f.app.project()->create_world();
  auto& state = world.entities();
  auto id = state.create();
  check(state.emplace<pinned>(id, live));
  auto inbox = state.requests();
  command_buffer pending;
  auto queued = pending.destroy(id);
  check(inbox.submit(std::move(pending)) == admission::accepted);
  check(state.inspect<pinned>(id, [&](const pinned& item) {
    world.request_stop();
    check(!world.stopped() && item.count == 1 && queued.status() == outcome::cancelled);
    check(inbox.emit(1) == admission::closed);
  }));
  check(world.stopped() && !live && !state.create());
}

struct stop_candidate {
  int& live;
  explicit stop_candidate(world* world, int* count) : live(*count) {
    world->request_stop();
    check(!world->stopped());
  }
  stop_candidate(const stop_candidate&) = delete;
  stop_candidate& operator=(const stop_candidate&) = delete;
  ~stop_candidate() { check(live == 1); } // 先回滚候选，再释放已有组件。
};

void stop_during_staging() {
  int live = 0;
  fixture f;
  check(f.app.start() == start_result::ready);
  auto& world = *f.app.project()->create_world();
  auto& state = world.entities();
  check(state.emplace<pinned>(state.create(), live));
  transaction tx;
  check(tx.emplace<stop_candidate>(tx.create(), &world, &live));
  command_buffer batch;
  auto result = batch.submit(std::move(tx));
  check(state.commit(batch));
  check(result.status() == outcome::cancelled && !result.created());
  check(world.stopped() && !live && !state.create());
}

void stop_during_commit() {
  int live = 0, calls = 0;
  fixture f;
  check(f.app.start() == start_result::ready);
  auto& world = *f.app.project()->create_world();
  auto& state = world.entities();
  check(world.systems().add<follower>({}, calls) && state.emplace<pinned>(state.create(), live));
  command_buffer batch;
  auto stop = std::shared_ptr<int>(new int, [&](int* p) {
    delete p;
    f.app.request_stop();
    f.app.poll();
    check(f.app.phase() == application_phase::stopping && !world.stopped());
    check(live == 1 && calls == 0);
  });
  auto first = batch.install(entity_id{}, std::move(stop));
  auto pending = batch.destroy({});
  check(state.commit(batch));
  check(first.status() == outcome::rejected && pending.status() == outcome::cancelled);
  check(world.stopped() && !live && calls == -1 && !state.create());
  f.app.poll();
  check(f.app.phase() == application_phase::stopped && calls == -1);
}

void extracted_stop() {
  fixture f;
  check(f.app.start() == start_result::ready);
  auto& world = *f.app.project()->create_world();
  auto& state = world.entities();
  auto inbox = state.requests();
  command_buffer batch;
  auto stop = std::shared_ptr<int>(new int, [&](int* p) {
    delete p;
    world.request_stop();
  });
  auto first = batch.install(entity_id{}, std::move(stop));
  auto pending = batch.destroy({});
  check(inbox.submit(std::move(batch)) == admission::accepted);
  check(!f.app.tick(0ms) && world.stopping() && !world.faulted());
  check(first.status() == outcome::rejected && pending.status() == outcome::cancelled);
}
void mailbox() {
  endpoint old;
  ticket left;
  std::vector<int> seen;
  ticket local;
  {
    fixture f;
    auto& s = f.open();
    auto id = s.create();
    old = s.requests();
    check(f.active->systems().add<produce>({}, id, local, seen));
    command_buffer batch;
    auto collision = batch.install(id, number{42});
    auto independent = batch.install(id, 7);
    check(old.submit(std::move(batch)) == admission::accepted &&
          old.emit(9) == admission::accepted);
    f.app.poll();
    check(collision.status() == outcome::pending && f.app.tick(0ms) && seen.empty());
    check(collision.status() == outcome::rejected && independent.status() == outcome::committed &&
          local.status() == outcome::committed);
    check(f.app.tick(0ms) && seen == std::vector{9});
    auto v = *s.version<number>(id);
    auto control = std::make_shared<ticket>();
    auto held = std::make_shared<int>(0);
    transaction cancel;
    check(cancel.emplace<cancel_install>(cancel.create(), control, held) &&
          cancel.replace(v, number{3}));
    *control = batch.submit(std::move(cancel));
    check(s.commit(batch) && control->status() == outcome::cancelled &&
          s.version<number>(id) == v && held.use_count() == 1);
    auto i = *s.version<int>(id);
    transaction tx;
    auto created = tx.create();
    check(tx.install(created, number{8}) && tx.replace(v, number{90}) && tx.remove<int>(i));
    auto rejected = batch.submit(std::move(tx));
    check(old.submit(std::move(batch)) == admission::accepted && s.replace(i, 4) &&
          f.app.tick(0ms));
    check(rejected.status() == outcome::rejected && !rejected.created() &&
          s.version<number>(id) == v);
    transaction success;
    auto child = success.create();
    check(success.install(child, number{1}) && success.replace(v, number{90}) &&
          success.remove<int>(*s.version<int>(id)));
    auto done = batch.submit(std::move(success));
    check(old.submit(std::move(batch)) == admission::accepted && f.app.tick(0ms) &&
          s.alive(done.created()));
    check(s.inspect<number>(id, [](auto& n) { check(n.value == 90); }) && !s.version<int>(id));
    // 负载在播放期间释放，重入不得落到当前批次。
    ticket deferred;
    auto ptr = std::shared_ptr<int>(new int, [&](int* p) {
      delete p;
      command_buffer inner;
      deferred = inner.install(id, 11);
      check(old.submit(std::move(inner)) == admission::accepted);
    });
    batch.install(entity_id{}, std::move(ptr));
    check(old.submit(std::move(batch)) == admission::accepted && f.app.tick(0ms) &&
          deferred.status() == outcome::pending);
    check(f.app.tick(0ms) && deferred.status() == outcome::committed);
    for (std::size_t j = 0; j < endpoint::capacity; ++j) {
      left = batch.destroy(id);
      check(old.submit(std::move(batch)) == admission::accepted);
    }
    auto retry = batch.destroy(id);
    check(old.submit(std::move(batch)) == admission::full && retry.status() == outcome::pending);
  }
  command_buffer after;
  after.destroy({});
  check(left.status() == outcome::cancelled && old.submit(std::move(after)) == admission::closed &&
        old.emit(1) == admission::closed);
}
void close_race() {
  fixture f;
  auto& s = f.open();
  auto inbox = s.requests();
  ticket result;
  admission accepted{};
  auto send = [&] {
    command_buffer request;
    result = request.destroy({});
    accepted = inbox.submit(std::move(request));
  };
#if !CAORS_PLATFORM_WEB
  std::thread thread(send);
  f.app.request_stop();
  thread.join();
#else
  send();
  f.app.request_stop();
#endif
  check((accepted == admission::accepted || accepted == admission::closed) &&
        result.status() == outcome::cancelled);
}
void failures() {
  int calls = 0;
  ticket result;
  {
    fixture f;
    auto& s = f.open();
    auto id = s.create();
    check(s.install(id, number{0}));
    check(f.active->systems().add<reject>({}, result) &&
          f.active->systems().add<follower>({}, calls) &&
          f.active->systems().after<follower, reject>());
    check(!f.app.tick(1ms) && f.active->systems().last_failure() == failure::system && calls == 0);
    check(result.status() == outcome::cancelled &&
          s.inspect<number>(id, [](auto& n) { check(n.value == 1); }));
  }
  check(calls == -1);
  fixture f;
  f.open();
  check(f.active->systems().add<follower>({}, calls) &&
        f.active->systems().after<follower, follower>());
  check(!f.app.tick(1ms) && f.active->systems().last_failure() == failure::dependency);
}
}
int main() {
  detached_schema();
  reflected();
  lifecycle();
  publication_failure();
  post_commit_failure();
  lifetime();
  changes_after_commit();
  check_hierarchy();
  check(schedule(false) == schedule(true));
  authorization();
  drain();
  mailbox();
  stop_during_inspect();
  stop_during_staging();
  stop_during_commit();
  extracted_stop();
  close_race();
  failures();
}
