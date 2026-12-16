// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "application/application.hpp"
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
  lifetime();
  hierarchy();
  check(schedule(false) == schedule(true));
  authorization();
  drain();
  failures();
}
