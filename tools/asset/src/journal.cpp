// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "journal.hpp"
#include <caors/base/sha256.h>
#include <caors/identity/guid.h>
#include <fstream>
#include <optional>
namespace gneiss::asset::tools::detail {
namespace {
namespace fs = std::filesystem;
std::string hash(std::string_view data) {
  auto digest = *caors::sha256(std::as_bytes(std::span{data}));
  return {reinterpret_cast<const char*>(digest.data()), digest.size()};
}
fs::path journal(fs::path path) {
  path += ".pending";
  return path;
}
std::optional<std::string> read(const fs::path& path, std::size_t limit) {
  auto status = fs::symlink_status(path);
  if (!fs::is_regular_file(status))
    return {};
  std::ifstream file(path, std::ios::binary | std::ios::ate);
  auto size = file.tellg();
  if (size < 0 || static_cast<std::uint64_t>(size) > limit)
    return {};
  std::string result(static_cast<std::size_t>(size), '\0');
  file.seekg(0);
  if (!file.read(result.data(), static_cast<std::streamsize>(result.size())) || file.peek() != EOF)
    return {};
  return result;
}
std::optional<fs::path> prepare_file(const fs::path& path, const std::string& text) {
  auto id = caors::guid::v4();
  if (!id)
    return {};
  auto tmp = path.parent_path() / (".journal-" + id->string());
  if (!fs::create_directory(tmp))
    return {};
  auto file = tmp / "data";
  std::ofstream out(file, std::ios::binary);
  out.write(text.data(), static_cast<std::streamsize>(text.size()));
  out.close();
  if (!out || read(file, text.size()) != text)
    return {};
  return file;
}
}
bool stage(const fs::path& path, const std::string& old, const std::string& next,
           std::size_t maximum, validator valid) {
  if (old.size() > maximum || next.empty() || next.size() > maximum ||
      fs::exists(fs::symlink_status(journal(path))) || !valid(old, next))
    return false;
  if (old.empty() ? fs::exists(fs::symlink_status(path)) : read(path, maximum) != old)
    return false;
  // 日志含旧、新完整字节与摘要，发布日志前不改动正式文件。
  auto body = old + '\0' + next;
  auto temp = prepare_file(path, hash(body) + body);
  if (!temp)
    return false;
  fs::rename(*temp, journal(path));
  fs::remove(temp->parent_path());
  return true;
}
bool recover(const fs::path& path, std::size_t maximum, validator valid) {
  auto log = read(journal(path), maximum * 2 + 33);
  if (!log || log->size() < 33 || hash(std::string_view(*log).substr(32)) != log->substr(0, 32))
    return false;
  auto split = log->find('\0', 32);
  if (split == log->npos)
    return false;
  auto old = log->substr(32, split - 32), next = log->substr(split + 1);
  if (old.size() > maximum || next.empty() || next.size() > maximum || !valid(old, next))
    return false;
  if (read(path, maximum) != next) {
    auto matches = [&] {
      return old.empty() ? !fs::exists(fs::symlink_status(path)) : read(path, maximum) == old;
    };
    if (!matches())
      return false;
    auto tmp = prepare_file(path, next);
    if (!tmp || !matches())
      return false;
    fs::rename(*tmp, path);
    fs::remove(tmp->parent_path());
  }
  if (read(path, maximum) != next || read(journal(path), log->size()) != log)
    return false;
  return fs::remove(journal(path));
}
}
