// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include <algorithm>
#include <emscripten.h>
#include <gneiss/application/application.h>
#include <gneiss/infrastructure/vfs/http.h>
#include <optional>

namespace {
using namespace gneiss;
using io::error;
struct session {
  application app;
  using load_job = caors::join_handle<asset::result<asset::snapshot<scene_record>>>;
  std::optional<load_job> scene, pending;
  bool load(std::optional<load_job>& slot, std::uint64_t revision, std::string path) {
    constexpr asset::ref<scene_record> ref{
        caors::guid::literal("28c9b77f-d4f1-4a07-a84e-1c8ac51d74aa")};
    auto& project = *app.project();
    auto& assets = project.assets();
    auto type = project.reflection()->registry.resolve<scene_record>().stable_id();
    if (!assets.set_source(ref.id(), {type, revision, std::move(path), 15}))
      return false;
    auto task = project.create_world()->spawn(assets.load_async(ref));
    if (!task)
      return false;
    slot.emplace(std::move(*task));
    return true;
  }
  double previous{}, longest{}, delay{};
  int status{};
  std::optional<caors::join_handle<int>> job;
  std::optional<caors::join_handle<io::result<io::bytes>>> cancelled;
  int turns{};

  caors::task<int> verify() {
    auto& storage = app.storage();
    auto& files = app.project()->files();
    auto transport = io::browser_fetch(storage);
    std::vector<vfs::http_entry> entries;
    for (auto name : {"item %", "large", "ignored", "gone", "changed", "slow"})
      entries.push_back({name, 8, "\"v1\""});
    for (auto name : {"scene", "pending"})
      entries.push_back({name, 15, "\"v1\""});
    auto provider = vfs::http(storage, "/files", std::move(entries), transport);
    if (!provider || !files.mount("res://", 0, *provider))
      co_return 1;
    auto file = co_await files.open("res://item %");
    if (!file)
      co_return 2;
    auto read = co_await file->read_at_async(2, 3);
    if (!read || read->view().size() != 3 || read->view()[0] != std::byte{'c'} ||
        read->view()[2] != std::byte{'e'})
      co_return 3;
    for (auto [name, expected] : {std::pair{"large", error::limit},
                                  {"ignored", error::unsupported},
                                  {"gone", error::range},
                                  {"changed", error::version}}) {
      auto entry = co_await files.open(std::string("res://") + name);
      if (!entry)
        co_return 4;
      auto bad = co_await entry->read_at_async(2, 3);
      if (bad || bad.error() != expected)
        co_return 5;
    }
    auto slow = co_await files.open("res://slow");
    if (!slow)
      co_return 6;
    auto wait = app.project()->create_world()->spawn(slow->read_at_async(2, 3));
    if (!wait)
      co_return 7;
    cancelled.emplace(std::move(*wait));
    co_return 0;
  }

  void advance() {
    if (app.phase() == application_phase::stopping) {
      app.poll();
      return;
    }
    if (!app.tick(simulation_clock::seconds{1.0 / 60}))
      status = 11;
    if (!status && job) {
      if (!job->ready())
        return;
      auto result = std::move(*job).try_get();
      job.reset();
      status = result ? *result : 8;
      if (!status && !cancelled)
        status = 9;
    }
    if (!status && cancelled) {
      if (!cancelled->ready()) {
        if (EM_ASM_INT({ return Module["slowHeaders"] ? 1 : 0; }))
          (void)cancelled->request_cancel();
        return;
      }
      auto outcome = std::move(*cancelled).try_get();
      cancelled.reset();
      if (!outcome || *outcome || outcome->error() != error::cancelled)
        status = 10;
      else if (!load(scene, 1, "res://scene"))
        status = 12;
    }
    if (!status && scene) {
      if (!scene->ready())
        return;
      auto loaded = std::move(*scene).try_get();
      scene.reset();
      if (!loaded || !*loaded || (**loaded)->revision != 53)
        status = 13;
      else if (!load(pending, 2, "res://pending"))
        status = 14;
    }
    // 等服务端响应头确实抵达后，再在正文尚未收完时停止。
    if (!status && pending && !pending->ready() &&
        !EM_ASM_INT({ return Module['pendingHeaders'] ? 1 : 0; }))
      return;
    if (!status && (!pending || pending->ready()))
      status = 15;
    app.request_stop();
    app.request_stop();
  }
  void poll() {
    double start = emscripten_get_now();
    // 记录响应头回调到下一轮宿主推进的最长等待时间。
    EM_ASM({
      if (Number.isFinite(Module.firstHeader)) {
        Module.callbackDelay =
            Math.max(Module.callbackDelay || 0, performance.now() - Module.firstHeader);
        delete Module.firstHeader;
      }
    });
    if (turns++)
      delay = std::max(delay, start - previous);
    advance();
    previous = emscripten_get_now();
    longest = std::max(longest, previous - start);
    if (app.phase() != application_phase::stopped)
      return;
    if (!status && (!pending->ready() || app.storage().state()->budget.used() || app.project()))
      status = 16;
    if (!status) {
      auto outcome = std::move(*pending).try_get();
      if (outcome && *outcome)
        status = 17;
    }
    emscripten_cancel_main_loop();
    EM_ASM(
        {
          document.body.textContent = "GNEISS_RESULT=" + $0 + " turns=" + $1 + " sync_ms=" + $2 +
                                      " gap_ms=" + $3 + " callback_ms=" + Module.callbackDelay;
        },
        status, turns, longest, delay);
  }
};
}
int main() {
  static session run;
  if (run.app.start() != start_result::ready)
    return 1;
  auto job = run.app.project()->create_world()->spawn(run.verify());
  if (!job)
    return 2;
  run.job.emplace(std::move(*job));
  emscripten_set_main_loop([] { run.poll(); }, 60, 0);
}
