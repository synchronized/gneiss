// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "infrastructure/vfs/http.hpp"
#include <caors/execution/manual_executor.h>
#include <emscripten.h>
#include <optional>

namespace {
using namespace gneiss;
using io::error;
struct session {
  io::runtime storage;
  vfs::mounts files;
  caors::manual_executor game{8};
  caors::async_runtime host;
  std::optional<caors::join_handle<int>> job;
  std::optional<caors::join_handle<io::result<io::bytes>>> cancelled;
  int turns{};
  int waiting{};

  caors::task<int> verify() {
    auto transport = io::browser_fetch(storage);
    std::vector<vfs::http_entry> entries;
    for (auto name : {"item %", "large", "ignored", "gone", "changed", "slow"})
      entries.push_back({name, 8, "\"v1\""});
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
    auto wait = host.root_scope().spawn(slow->read_at_async(2, 3), caors::executor_ref{game});
    if (!wait)
      co_return 7;
    cancelled.emplace(std::move(*wait));
    co_return 0;
  }

  void poll() {
    ++turns;
    bool started = cancelled.has_value();
    game.poll_n(8);
    if (started && ++waiting >= 3 && !cancelled->ready())
      (void)cancelled->request_cancel();
    if (!job->ready() || !host.drained())
      return;
    auto result = std::move(*job).try_get();
    int status = result ? *result : 8;
    if (!status && (!cancelled || turns < 3 || storage.state()->budget.used() != 0))
      status = 9;
    if (!status) {
      auto outcome = std::move(*cancelled).try_get();
      if (!outcome || *outcome || outcome->error() != error::cancelled)
        status = 10;
    }
    game.close();
    emscripten_cancel_main_loop();
    EM_ASM({ document.body.textContent = "GNEISS_RESULT=" + $0; }, status);
  }
};
}
int main() {
  static session run;
  auto job = run.host.root_scope().spawn(run.verify(), caors::executor_ref{run.game});
  if (!job)
    return 1;
  run.job.emplace(std::move(*job));
  emscripten_set_main_loop([] { run.poll(); }, 60, 0);
}
