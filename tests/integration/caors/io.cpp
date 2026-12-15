// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "function/io/http.hpp"
#include <caors/execution/manual_executor.h>
#include <cstdlib>
#include <iostream>
#include <source_location>

namespace {
using namespace gneiss;
using io::error;
void check(bool ok, std::source_location at = std::source_location::current()) {
  if (!ok) {
    std::cerr << "IO 检查失败 " << at.line() << std::endl;
    std::abort();
  }
}
io::bytes data(std::string_view s) { return io::bytes::copy(std::as_bytes(std::span{s})); }
std::string_view text(const io::bytes& b) {
  return {reinterpret_cast<const char*>(b.view().data()), b.view().size()};
}

template <class T> T run(caors::task<T> task) {
  caors::manual_executor game{8};
  caors::async_runtime host;
  auto job = host.root_scope().spawn(std::move(task), caors::executor_ref{game});
  check(bool(job));
  while (!job->ready())
    game.poll();
  check(host.drained());
  game.close();
  return std::move(*job).get();
}
struct chunks final : io::source {
  io::read_task read_some(std::uint64_t offset, std::size_t count) const override {
    std::string_view value = "abcdef";
    if (offset >= value.size())
      co_return io::bytes{};
    co_return data(value.substr(static_cast<std::size_t>(offset), std::min<std::size_t>(2, count)));
  }
};

void ranges() {
  io::runtime rt;
  auto source = std::make_shared<chunks>();
  io::file_handle f{rt.state(), source, std::nullopt};
  check(!f.size() && text(*run(f.read_at_async(1, 4))) == "bcde");
  check(run(f.read_at_async(UINT64_MAX, 2)).error() == error::range);
  check(run(f.read_at_async(4, 3)).error() == error::truncated);
  check(text(*run(f.read_all_async(6))) == "abcdef");
  check(run(f.read_all_async(5)).error() == error::limit);
  io::runtime tiny{1};
  io::file_handle constrained{tiny.state(), source, 6};
  check(run(constrained.read_all_async(6)).error() == error::budget);
  auto empty = io::file_handle::memory(rt.state(), {});
  check(empty.size() == 0 && run(empty.read_at_async(0, 0))->view().empty());
  check(!run(empty.read_at_async(1, 0)));
  auto late = f.read_at_async(0, 2);
  rt.close();
  check(run(std::move(late)).error() == error::closed);
}

void ownership() {
  io::runtime rt;
  auto& budget = rt.state()->budget;
  io::bytes retained;
  {
    caors::byte_buffer b{budget};
    b.append(data("abcdef").view());
    auto charge = budget.used();
    auto frozen = std::move(b).freeze();
    check(frozen && charge > 0);
    auto f = io::file_handle::memory(rt.state(), *frozen);
    auto sub = f.subrange(1, 4);
    auto task = sub->read_at_async(1, 2);
    sub = io::file_handle{};
    f = {};
    retained = *run(std::move(task));
    check(retained.view().data() == frozen->view().data() + 2 && budget.used() == charge);
  }
  check(budget.used() > 0 && text(retained) == "cd");
  auto independent = io::bytes::copy(retained.view());
  retained = {};
  check(budget.used() == 0 && text(independent) == "cd");
}
struct broken final : vfs::provider {
  vfs::open_task open(std::string) const override { co_return caors::unexpected{error::failed}; }
};

void paths() {
  for (auto bad : {"a", "Res://abc", "res://../a", "res://a/../../b", "res://a\\b", "res://a?b",
                   "res://a#b", "res://\xc0\x80", "res://\xed\xa0\x80"})
    check(!vfs_path::parse(bad));
  check(vfs_path::parse("res://A//b/.././c")->string() == "res://A/c");
  io::runtime rt;
  vfs::mounts mounts;
  auto parent = io::file_handle::memory(rt.state(), data("01234567"));
  check(!vfs::package(parent, {{"bad", 4, 5}}));
  check(!vfs::package(parent, {{"x", 0, 1}, {"a/../x", 4, 1}}));
  auto pkg = vfs::package(parent, {{"item", 2, 3}});
  parent = {};
  auto fallback = vfs::memory(rt, {{"a/item", data("base")}, {"a/other", data("ok")}});
  check(pkg && fallback && mounts.mount("res://", 99, *fallback) &&
        mounts.mount("res://a", 1, *pkg));
  check(!mounts.mount("res://./a", 1, *fallback));
  check(run(mounts.open("res://a/Item")).error() == error::not_found);
  check(text(*run(run(mounts.open("res://a/other"))->read_all_async(10))) == "ok");
  auto pending = mounts.open("res://a/item");
  check(mounts.unmount("res://a", 1) && mounts.mount("res://a", 2, std::make_shared<broken>()));
  check(run(mounts.open("res://a/item")).error() == error::failed);
  auto file = run(std::move(pending));
  auto late = mounts.open("res://a/item");
  mounts.close();
  check(file && text(*run(file->read_all_async(3))) == "234");
  check(run(std::move(late)).error() == error::closed);
}
struct transport final : vfs::http_transport {
  vfs::http_response response{206, "bytes 1-2/4", "\"v1\"", data("bb")};
  caors::task<io::result<vfs::http_response>>
  fetch(std::string url, std::string tag, std::uint64_t offset, std::size_t count) const override {
    check(url == "https://example.org/dir/x%20%25" && tag == "\"v1\"" && offset == 1 && count == 2);
    co_return response;
  }
};
void http() {
  io::runtime rt;
  auto t = std::make_shared<transport>();
  vfs::http_entry entry{"dir/x %", 4, "\"v1\""};
  check(!vfs::http(rt, "https://example.org", {entry, entry}, t));
  auto m = vfs::http(rt, "https://example.org", {entry}, t);
  auto f = run((*m)->open("dir/x %"));
  auto read = [&] { return run(f->read_at_async(1, 2)); };
  check(text(*read()) == "bb");
  t->response.status = 200;
  check(read().error() == error::unsupported);
  t->response.status = 416;
  check(read().error() == error::range);
  t->response.status = 206;
  t->response.range = "bytes 0-1/4";
  check(read().error() == error::range);
  t->response.etag = "\"v2\"";
  check(read().error() == error::version);
}
}
int main() {
  ranges();
  ownership();
  paths();
  http();
}
