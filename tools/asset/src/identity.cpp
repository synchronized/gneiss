// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "identity.hpp"
#include <caors/base/sha256.h>
#include <charconv>
#include <fstream>
#include <set>

namespace gneiss::asset::tools {
namespace {
namespace fs = std::filesystem;
constexpr std::size_t maximum = 1u << 20;
bool valid_key(std::string_view s) {
  return !s.empty() && s.size() <= 128 &&
         s.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._-") ==
             s.npos;
}
bool valid(const identities& value) {
  if (!value.source || !value.revision || value.entries.size() > 4096)
    return false;
  std::set<caors::guid> used{value.source};
  for (auto& [k, v] : value.entries)
    if (!valid_key(k) || !v.asset || !used.insert(v.asset).second)
      return false;
  return true;
}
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
  auto tmp = path.parent_path() / (".identity-" + id->string());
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
bool transition(const identities& old, const identities& next) {
  if (!valid(next) || old.revision == UINT64_MAX || next.revision != old.revision + 1)
    return false;
  if (!old.revision)
    return old == identities{};
  if (!valid(old) || old.source != next.source)
    return false;
  for (auto& [k, v] : old.entries) {
    auto item = next.entries.find(k);
    if (item == next.entries.end() || item->second.asset != v.asset ||
        (v.removed && !item->second.removed))
      return false;
  }
  return true;
}
}
outcome<identities> reconcile(const identities& previous, std::span<const std::string> keys) {
  if ((previous != identities{} && !valid(previous)) || previous.revision == UINT64_MAX ||
      keys.size() > 4096)
    return caors::unexpected{problem::invalid_input};
  auto next = previous;
  if (!next.source) {
    auto id = caors::guid::v4();
    if (!id)
      return caors::unexpected{problem::invalid_output};
    next.source = *id;
  }
  std::set<std::string> seen;
  for (auto& k : keys) {
    if (!valid_key(k))
      return caors::unexpected{problem::invalid_input};
    if (!seen.insert(k).second)
      return caors::unexpected{problem::duplicate};
    auto found = next.entries.find(k);
    if (found != next.entries.end()) {
      if (found->second.removed)
        return caors::unexpected{problem::duplicate};
      continue;
    }
    auto id = caors::guid::v4();
    if (!id)
      return caors::unexpected{problem::invalid_output};
    next.entries.emplace(k, mapping{*id});
  }
  for (auto& [k, v] : next.entries)
    if (!seen.contains(k))
      v.removed = true;
  if (next == previous)
    return next;
  ++next.revision;
  if (!transition(previous, next))
    return caors::unexpected{problem::invalid_output};
  return next;
}
std::string encode_identities(const identities& value) {
  if (!valid(value))
    return {};
  auto text = "GNMETA1 " + value.source.string() + " " + std::to_string(value.revision) + "\n";
  for (auto& [k, v] : value.entries)
    text += (v.removed ? "- " : "+ ") + k + " " + v.asset.string() + "\n";
  return text;
}
std::optional<identities> parse_identities(std::string_view text) {
  if (text.size() > maximum || !text.starts_with("GNMETA1 ") || text.size() < 47 || text[44] != ' ')
    return {};
  auto id = caors::guid::parse(text.substr(8, 36));
  auto end = text.find('\n', 45);
  if (!id || end == text.npos)
    return {};
  identities value{*id, 0, {}};
  auto [p, ec] = std::from_chars(text.data() + 45, text.data() + end, value.revision);
  if (ec != std::errc{} || p != text.data() + end)
    return {};
  auto rest = text.substr(end + 1);
  while (!rest.empty()) {
    auto sep = rest.find(' ', 2);
    if (rest.size() < 40 || (rest[0] != '-' && rest[0] != '+') || rest[1] != ' ' ||
        sep == rest.npos || sep + 38 > rest.size() || rest[sep + 37] != '\n')
      return {};
    auto asset = caors::guid::parse(rest.substr(sep + 1, 36));
    if (!asset ||
        !value.entries
             .emplace(std::string(rest.substr(2, sep - 2)), mapping{*asset, rest[0] == '-'})
             .second)
      return {};
    rest.remove_prefix(sep + 38);
  }
  if (encode_identities(value) != text)
    return {};
  return value;
}
bool stage_identity(const fs::path& path, const identities& previous, const identities& candidate) {
  if (!transition(previous, candidate) || fs::exists(fs::symlink_status(journal(path))))
    return false;
  auto old = encode_identities(previous), next = encode_identities(candidate);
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
bool recover_identity(const fs::path& path) {
  auto log = read(journal(path), maximum * 2 + 33);
  if (!log || log->size() < 33 || hash(std::string_view(*log).substr(32)) != log->substr(0, 32))
    return false;
  auto split = log->find('\0', 32);
  if (split == log->npos)
    return false;
  auto old = log->substr(32, split - 32), next = log->substr(split + 1);
  auto before = old.empty() ? std::optional{identities{}} : parse_identities(old);
  auto after = parse_identities(next);
  if (!before || !after || !transition(*before, *after))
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
