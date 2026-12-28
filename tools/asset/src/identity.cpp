// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "identity.h"
#include "journal.h"
#include <algorithm>
#include <charconv>
#include <set>
#include <sstream>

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
  if (!value.programs.empty() && (!value.entries.contains("shader") || value.programs.size() > 64))
    return false;
  for (auto& [key, pair] : value.programs)
    if (!valid_key(key) || !valid_key(pair.vertex) || !valid_key(pair.fragment))
      return false;
  if (value.features.size() > 64)
    return false;
  std::set<std::string> names, macros;
  for (auto& [id, f] : value.features) {
    if (!id || !valid_key(f.name) || !valid_key(f.macro) || !names.insert(f.name).second ||
        !macros.insert(f.macro).second || f.domain.empty() || f.domain.size() > 64 ||
        (f.fallback && !f.domain.contains(*f.fallback)) || f.programs.empty())
      return false;
    for (auto& program : f.programs)
      if (!value.programs.contains(program))
        return false;
  }
  if (value.pbr_template && (value.pbr_template == value.source || value.entries.empty() ||
                             !std::ranges::all_of(value.entries, [&](const auto& pair) {
                               return pair.first.starts_with("glb.") &&
                                      pair.second.asset != value.pbr_template;
                             })))
    return false;
  for (const auto& [key, order] : value.slots) {
    if (!key.starts_with("glb.mesh.") || !value.entries.contains(key) || order.empty() ||
        order.size() > 256)
      return false;
    std::set<caors::guid> unique;
    for (auto id : order)
      if (!id || !unique.insert(id).second)
        return false;
  }
  const auto& [digest, keys] = value.locations;
  if (digest.empty() != keys.empty() ||
      (!digest.empty() &&
       (digest.size() != 64 || digest.find_first_not_of("0123456789abcdef") != digest.npos)))
    return false;
  std::set<std::string> located;
  for (auto& [locator, location] : keys) {
    auto& [key, hint] = location;
    if (hint.size() != 16 || hint.find_first_not_of("0123456789abcdef") != hint.npos)
      return false;
    auto entry = value.entries.find(key);
    if (!valid_key(locator) || entry == value.entries.end() || entry->second.removed ||
        !located.insert(key).second)
      return false;
  }
  std::set<caors::guid> used{value.source};
  for (auto& [k, v] : value.entries)
    if (!valid_key(k) || !v.asset || !used.insert(v.asset).second)
      return false;
  return true;
}
bool transition(const identities& old, const identities& next) {
  if (!valid(next) || old.revision == UINT64_MAX || next.revision != old.revision + 1)
    return false;
  if (!old.revision)
    return old == identities{};
  if (!valid(old) || old.source != next.source)
    return false;
  // 已有逻辑槽不能移动或增删，只允许在原位置替换消失的源 GUID。
  for (const auto& [key, order] : old.slots) {
    auto found = next.slots.find(key);
    if (found == next.slots.end() || found->second.size() != order.size())
      return false;
    if (found->second == order)
      continue;
    if (next.entries.at(key).removed)
      return false;
    for (std::size_t i = 0; i < order.size(); ++i)
      if (found->second[i] != order[i] && std::ranges::find(order, found->second[i]) != order.end())
        return false;
  }
  for (auto& [k, v] : old.entries) {
    auto item = next.entries.find(k);
    if (item == next.entries.end() || item->second.asset != v.asset ||
        (v.removed && !item->second.removed))
      return false;
  }
  return true;
}
}
outcome<identities> reconcile(const identities& previous, std::span<const std::string> keys,
                              source_locations locations, caors::guid pbr_template,
                              const slot_orders& updates) {
  if ((previous != identities{} && !valid(previous)) || previous.revision == UINT64_MAX ||
      keys.size() > 4096)
    return caors::unexpected{problem::invalid_input};
  auto next = previous;
  next.locations = std::move(locations);
  if (pbr_template)
    next.pbr_template = pbr_template;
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
  for (const auto& [key, order] : updates) {
    if (!seen.contains(key))
      return caors::unexpected{problem::invalid_input};
    next.slots.insert_or_assign(key, order);
  }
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
  if (value.pbr_template)
    text += "T " + value.pbr_template.string() + "\n";
  for (const auto& [key, order] : value.slots) {
    text += "M " + key;
    for (auto id : order)
      text += " " + id.string();
    text += "\n";
  }
  if (!value.locations.keys.empty())
    text += "S " + value.locations.digest + "\n";
  for (auto& [locator, location] : value.locations.keys)
    text += "L " + locator + " " + location.key + " " + location.hint + "\n";
  for (auto& [key, pair] : value.programs)
    text += "P " + key + " " + pair.vertex + " " + pair.fragment + "\n";
  for (auto& [key, pair] : value.programs)
    if (pair.material_only)
      text += "R " + key + "\n";
  for (auto& [id, f] : value.features) {
    text += "F " + id.string() + " " + f.name + " " + f.macro + " " +
            (f.fallback ? std::to_string(*f.fallback) : "-") + " " +
            std::to_string(f.domain.size());
    for (auto [logical, encoded] : f.domain)
      text += " " + std::to_string(logical) + " " + std::to_string(encoded);
    for (auto& program : f.programs)
      text += " " + program;
    text += "\n";
  }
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
    if (rest.starts_with("M ")) {
      auto nl = rest.find('\n');
      if (nl == rest.npos)
        return {};
      std::istringstream input{std::string(rest.substr(2, nl - 2))};
      std::string key, token;
      if (!(input >> key))
        return {};
      auto [it, inserted] = value.slots.try_emplace(key);
      if (!inserted)
        return {};
      while (input >> token) {
        auto slot_id = caors::guid::parse(token);
        if (!slot_id || it->second.size() >= 256)
          return {};
        it->second.push_back(*slot_id);
      }
      rest.remove_prefix(nl + 1);
      continue;
    }
    if (rest.starts_with("T ")) {
      if (rest.size() < 39 || rest[38] != '\n')
        return {};
      auto guid = caors::guid::parse(rest.substr(2, 36));
      if (!guid || !*guid)
        return {};
      value.pbr_template = *guid;
      rest.remove_prefix(39);
      continue;
    }
    if (rest.starts_with("S ") || rest.starts_with("L ")) {
      auto nl = rest.find('\n');
      if (nl == rest.npos)
        return {};
      auto line = rest.substr(2, nl - 2);
      if (rest.front() == 'S')
        value.locations.digest = line;
      else {
        auto sep = line.find(' ');
        auto last = line.rfind(' ');
        if (sep == last ||
            !value.locations.keys
                 .emplace(line.substr(0, sep),
                          source_location{std::string(line.substr(sep + 1, last - sep - 1)),
                                          std::string(line.substr(last + 1))})
                 .second)
          return {};
      }
      rest.remove_prefix(nl + 1);
      continue;
    }
    if (rest.starts_with("R ")) {
      auto nl = rest.find('\n');
      if (nl == rest.npos)
        return {};
      auto it = value.programs.find(std::string(rest.substr(2, nl - 2)));
      if (it == value.programs.end() || it->second.material_only)
        return {};
      it->second.material_only = true;
      rest.remove_prefix(nl + 1);
      continue;
    }
    if (rest.starts_with("F ")) {
      auto nl = rest.find('\n');
      if (nl == rest.npos)
        return {};
      std::istringstream input{std::string(rest.substr(2, nl - 2))};
      input.imbue(std::locale::classic());
      shader_feature f;
      std::string key, fallback, program;
      std::uint32_t count;
      if (!(input >> key >> f.name >> f.macro >> fallback >> count) || count > 64)
        return {};
      auto guid = caors::guid::parse(key);
      if (!guid || value.features.size() >= 64)
        return {};
      if (fallback != "-") {
        auto fallback_end = fallback.data() + fallback.size();
        auto [last, error] = std::from_chars(fallback.data(), fallback_end, f.fallback.emplace());
        if (error != std::errc{} || last != fallback_end)
          return {};
      }
      for (std::uint32_t i = 0; i < count; ++i) {
        std::uint32_t logical, encoded;
        if (!(input >> logical >> encoded) || !f.domain.emplace(logical, encoded).second)
          return {};
      }
      while (input >> program)
        if (f.programs.size() >= 64 || !f.programs.insert(program).second)
          return {};
      if (!value.features.emplace(*guid, std::move(f)).second)
        return {};
      rest.remove_prefix(nl + 1);
      continue;
    }
    if (rest.starts_with("P ")) {
      auto nl = rest.find('\n');
      if (nl == rest.npos)
        return {};
      auto line = rest.substr(2, nl - 2);
      auto a = line.find(' ');
      if (a == line.npos)
        return {};
      auto b = line.find(' ', a + 1);
      if (b == line.npos || !value.programs
                                 .emplace(std::string(line.substr(0, a)),
                                          program_pair{std::string(line.substr(a + 1, b - a - 1)),
                                                       std::string(line.substr(b + 1))})
                                 .second)
        return {};
      rest.remove_prefix(nl + 1);
      continue;
    }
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
namespace {
bool check_transition(std::string_view old, std::string_view next) {
  auto before = old.empty() ? std::optional{identities{}} : parse_identities(old);
  auto after = parse_identities(next);
  if (!before || !after || !transition(*before, *after))
    return false;
  return true;
}
}
bool stage_identity(const fs::path& path, const identities& previous, const identities& candidate) {
  return transition(previous, candidate) &&
         detail::stage(path, encode_identities(previous), encode_identities(candidate), maximum,
                       check_transition);
}
bool recover_identity(const fs::path& path) {
  return detail::recover(path, maximum, check_transition);
}
}
