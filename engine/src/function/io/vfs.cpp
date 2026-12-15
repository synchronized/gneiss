// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "function/io/vfs.hpp"
#include <algorithm>
namespace gneiss {
namespace {
bool utf8(std::string_view s) {
  for (std::size_t i = 0; i < s.size();) {
    unsigned c = static_cast<unsigned char>(s[i++]);
    if (c < 128) {
      if (c < 32 || c == 127)
        return false;
      continue;
    }
    if (c < 0xc2 || c > 0xf4)
      return false;
    unsigned n = c < 0xe0 ? 1 : c < 0xf0 ? 2 : 3;
    if (n > s.size() - i)
      return false;
    unsigned code = c & (0x7fU >> (n + 1));
    for (unsigned j = 0; j < n; ++j) {
      unsigned b = static_cast<unsigned char>(s[i++]);
      if ((b & 0xc0) != 0x80)
        return false;
      code = (code << 6) | (b & 63);
    }
    if ((n == 2 && code < 0x800) || (n == 3 && code < 0x10000) ||
        (code >= 0xd800 && code <= 0xdfff) || code > 0x10ffff)
      return false;
  }
  return true;
}
}

io::result<vfs_path> vfs_path::parse(std::string_view text) {
  auto pos = text.find("://");
  if (pos == text.npos || !pos || text.front() < 'a' || text.front() > 'z' || !utf8(text) ||
      text.find_first_of("\\?#") != text.npos || text.find(':', pos + 1) != text.npos)
    return caors::unexpected{io::error::invalid};
  for (auto c : text.substr(0, pos))
    if (!(c >= 'a' && c <= 'z') && !(c >= '0' && c <= '9') && c != '+' && c != '-' && c != '.')
      return caors::unexpected{io::error::invalid};
  std::string out{text.substr(0, pos + 3)};
  text.remove_prefix(pos + 3);
  std::vector<std::size_t> marks;
  while (!text.empty()) {
    auto end = text.find('/');
    auto part = text.substr(0, end);
    text.remove_prefix(end == text.npos ? text.size() : end + 1);
    if (part == "." || part.empty())
      continue;
    if (part == "..") {
      if (marks.empty())
        return caors::unexpected{io::error::invalid};
      out.resize(marks.back());
      marks.pop_back();
      continue;
    }
    marks.push_back(out.size());
    if (marks.size() > 1)
      out += '/';
    out += part;
  }
  return vfs_path{std::move(out)};
}

namespace vfs {
result<std::string> relative_path(std::string_view path) {
  if (path.empty() || path.front() == '/')
    return caors::unexpected{error::invalid};
  auto parsed = vfs_path::parse("local://" + std::string(path));
  if (!parsed || parsed->path().empty())
    return caors::unexpected{error::invalid};
  return std::string(parsed->path());
}
result<mount_source> memory(io::runtime& runtime, std::vector<memory_entry> entries) {
  auto out = std::make_shared<file_index>();
  for (auto& e : entries) {
    auto path = relative_path(e.path);
    if (!path ||
        !out->files.emplace(*path, file_handle::memory(runtime.state(), std::move(e.data))).second)
      return caors::unexpected{error::invalid};
  }
  return mount_source{out};
}

result<mount_source> package(const file_handle& parent, const std::vector<package_entry>& entries) {
  if (!parent.valid() || !parent.size())
    return caors::unexpected{error::invalid};
  auto out = std::make_shared<file_index>();
  for (auto& e : entries) {
    auto path = relative_path(e.path);
    auto child = parent.subrange(e.offset, e.length);
    if (!child)
      return caors::unexpected{child.error()};
    if (!path || !out->files.emplace(*path, std::move(*child)).second)
      return caors::unexpected{error::invalid};
  }
  return mount_source{out};
}

result<void> mounts::mount(std::string_view prefix, int priority, mount_source source) {
  auto path = vfs_path::parse(prefix);
  if (!path || !source)
    return caors::unexpected{error::invalid};
  std::lock_guard lock(mutex_);
  if (*closed_)
    return caors::unexpected{error::closed};
  auto next = std::make_shared<table>(*current_);
  for (auto& e : *next)
    if (e.prefix == path->string() && e.priority == priority)
      return caors::unexpected{error::invalid};
  next->push_back({std::string(path->string()), priority, std::move(source)});
  std::sort(next->begin(), next->end(), [](auto& a, auto& b) {
    return a.prefix.size() != b.prefix.size() ? a.prefix.size() > b.prefix.size()
                                              : a.priority > b.priority;
  });
  current_ = std::move(next);
  return {};
}
result<void> mounts::unmount(std::string_view prefix, int priority) {
  auto path = vfs_path::parse(prefix);
  if (!path)
    return caors::unexpected{error::invalid};
  std::unique_lock lock(mutex_);
  if (*closed_)
    return caors::unexpected{error::closed};
  auto next = std::make_shared<table>(*current_);
  if (!std::erase_if(*next,
                     [&](auto& e) { return e.prefix == path->string() && e.priority == priority; }))
    return caors::unexpected{error::not_found};
  auto old = std::exchange(current_, std::move(next));
  lock.unlock();
  return {};
}
open_task mounts::open(std::string_view path) const {
  auto parsed = vfs_path::parse(path);
  std::lock_guard lock(mutex_);
  return resolve(current_, closed_, std::move(parsed));
}
open_task mounts::resolve(std::shared_ptr<const table> snapshot,
                          std::shared_ptr<std::atomic_bool> closed, result<vfs_path> path) {
  if (*closed)
    co_return caors::unexpected{error::closed};
  if (!path || path->path().empty())
    co_return caors::unexpected{error::invalid};
  for (auto& e : *snapshot) {
    auto rest = path->string();
    if (!rest.starts_with(e.prefix))
      continue;
    rest.remove_prefix(e.prefix.size());
    if (!e.prefix.ends_with('/')) {
      if (!rest.starts_with('/'))
        continue;
      rest.remove_prefix(1);
    }
    if (*closed)
      co_return caors::unexpected{error::closed};
    auto opened = co_await e.source->open(std::string(rest));
    if (*closed)
      co_return caors::unexpected{error::closed};
    if (opened || opened.error() != error::not_found)
      co_return std::move(opened);
  }
  co_return caors::unexpected{error::not_found};
}
void mounts::close() {
  std::shared_ptr<const table> old;
  std::lock_guard lock(mutex_);
  *closed_ = true;
  old = std::move(current_);
}
} // namespace vfs
} // namespace gneiss
