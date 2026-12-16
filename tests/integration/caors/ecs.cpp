// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "application/application.hpp"
#include "function/world/component.hpp"
#include "function/world/scheduler.hpp"
#include <caors/platform/detection.h>
#include <iostream>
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
struct fixture {
  application app;
  scheduler& open() {
    check(app.start() == start_result::ready);
    return app.project()->create_world()->entities();
  }
  ~fixture() {
    app.request_stop();
    app.poll();
  }
};
struct number {
  int value;
};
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
  return !builder.type<number>(number_id)
              .property<&number::value>("value")(ser::field{})
              .capability<component>(
                  {component_adapter::describe<number>(component_role::authoring, true)})
              .metadata(ser::record{})
              .commit()
              .failed();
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
  check(!s.replace(old, ref) && s.destroy(id) && live == 0 && ref.use_count() == 1);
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
void hierarchy() {
  fixture f;
  auto& s = f.open();
  auto p = s.create(), c = s.create(), d = s.create();
  auto scene = caors::guid::literal("ce35e20a-403d-4421-aa04-0183534c024a");
  auto foreign = s.create(scene);
  caors::transform t;
  t.translation.x = 3;
  check(s.install(p, t) && s.reparent(c, p) && s.reparent(d, c) && !s.reparent(p, d) &&
        !s.reparent(c, foreign));
  check(!s.matrix(d) && s.propagate() && (*s.matrix(d))[3].x == 3);
  auto revision = s.pose_revision(d);
  check(s.propagate() && s.pose_revision(d) == revision);
  check(s.reparent(c, {}, preservation::world) && s.propagate() && (*s.matrix(d))[3].x == 3);
  t.scale.x = 0;
  check(s.replace(*s.version<caors::transform>(p), t) && !s.reparent(c, p, preservation::world) &&
        !s.parent(c));
  t.scale.x = 2;
  check(s.replace(*s.version<caors::transform>(p), t));
  caors::transform angled;
  angled.rotation = glm::angleAxis(.7f, caors::vec3{0, 0, 1});
  check(s.install(d, angled) && !s.reparent(d, p, preservation::world) && s.parent(d) == c);
  check(s.transfer(c, scene, foreign) && s.scene(d) == scene &&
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
  scheduler& state;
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
  check(s.use_workers(pool) && s.attach(count) && s.provide<config>(10));
  auto id = s.create();
  check(s.install(id, number{0}));
  for (int i = 1; i < 64; ++i)
    check(s.install(s.create(), number{i}));
  auto old = *s.version<number>(id);
  check(s.add<observe>({}, events, escaped, s));
  check(s.add<increment>({phase::update, affinity::worker, false, 4}, worker,
                         std::this_thread::get_id()));
  check(s.after<observe, increment>() && s.add<fixed_count>({phase::fixed}, steps) &&
        !s.add<fixed_count>({}, steps));
  f.app.poll();
  check(count == 0);
  check(f.app.tick(20ms) && count == 64 && steps == 1 && events.empty());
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
  check(s.install(id, number{7}) && s.add<read_context>({}, id, borrowed) && f.app.tick(0ms));
  check(!borrowed->visit([](entity_id, const number&) {}));
  check(s.install(id, caors::transform{}) && s.add<invalid_pose>() && !f.app.tick(0ms));
  check(s.inspect<caors::transform>(id, [](auto& pose) { check(pose.rotation.w == 1); }));
  fixture missing;
  auto& state = missing.open();
  check(state.add<need_resource>() && !missing.app.tick(1ms) &&
        state.last_failure() == failure::missing_binding);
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
  check(other->entities().add<fixed_count>({phase::fixed}, other_steps));
  check(s.use_workers(std::make_shared<workers>(2)) &&
        s.add<failed_shard>({phase::update, affinity::worker, false, 1}, ended, tickets));
  check(s.add<follower>({}, calls) && s.after<follower, failed_shard>());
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
    check(s.add<produce>({}, id, local, seen));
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
    check(s.add<reject>({}, result) && s.add<follower>({}, calls) && s.after<follower, reject>());
    check(!f.app.tick(1ms) && s.last_failure() == failure::system && calls == 0);
    check(result.status() == outcome::cancelled &&
          s.inspect<number>(id, [](auto& n) { check(n.value == 1); }));
  }
  check(calls == -1);
  fixture f;
  auto& s = f.open();
  check(s.add<follower>({}, calls) && s.after<follower, follower>());
  check(!f.app.tick(1ms) && s.last_failure() == failure::dependency);
}
}
int main() {
  reflected();
  lifetime();
  hierarchy();
  check(schedule(false) == schedule(true));
  authorization();
  drain();
  mailbox();
  extracted_stop();
  close_race();
  failures();
}
