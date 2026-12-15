// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "resource/asset/artifact.hpp"
#include <cstring>
#include <set>

namespace gneiss::asset {
namespace {
// 仅在已验证长度的固定区间内读取。字段按小端编码，GUID 与摘要保持标准字节顺序。
using view = std::span<const std::byte>;
std::uint32_t u32(view v, std::size_t pos) {
  std::uint32_t value{};
  for (unsigned i = 0; i < 4; ++i)
    value |= std::to_integer<std::uint32_t>(v[pos + i]) << (8 * i);
  return value;
}
std::uint64_t u64(view v, std::size_t pos) {
  return u32(v, pos) | (std::uint64_t{u32(v, pos + 4)} << 32);
}
caors::guid guid(view v, std::size_t pos) {
  caors::guid::byte_array b;
  std::memcpy(b.data(), v.data() + pos, b.size());
  return caors::guid::from_bytes(b);
}
caors::sha256_digest digest(view v, std::size_t pos) {
  caors::sha256_digest b;
  std::memcpy(b.data(), v.data() + pos, b.size());
  return b;
}
constexpr std::size_t min_file = 112 + 72 + 1;
constexpr std::size_t max_file = 64u << 20;
}
bool valid_dependencies(std::span<const dependency> deps) {
  if (deps.size() > 256)
    return false;
  std::set<key> seen;
  for (const auto& dep : deps) {
    if (!dep.target.first || !dep.type || !seen.insert(dep.target).second ||
        dep.need > requirement::optional_skip || dep.ownership > binding::pinned ||
        dep.when > stage::before_publish)
      return false;
    if (dep.need == requirement::reference) {
      if (dep.ownership != binding::identity || dep.when != stage::deferred)
        return false;
    } else if (dep.when == stage::deferred &&
               (dep.need != requirement::optional_skip || dep.ownership != binding::live))
      return false;
  }
  return true;
}
result<artifact> read_loose(const io::bytes& file, caors::guid id, const source& target) {
  const auto v = file.view();
  if (!target.expected || !id || !target.type.value())
    return caors::unexpected{error::invalid};
  if (v.size() < min_file || v.size() > max_file || v.size() != target.limit ||
      u64(v, 72) != v.size())
    return caors::unexpected{error::bounds};
  if (std::memcmp(v.data(), "GNLA", 4) != 0)
    return caors::unexpected{error::corrupt};
  const auto version = u32(v, 4), count = u32(v, 36);
  if ((version != 1 && version != 2) || (version == 1 && count) || u32(v, 8) != 112 || u32(v, 12) ||
      u32(v, 16) || u32(v, 20) != 1 || u32(v, 28) != 1 || u32(v, 104) != 1 || u32(v, 108))
    return caors::unexpected{error::unsupported};
  if ((u32(v, 24) != 1 && u32(v, 24) != 2) ||
      (target.format != encoding::json && target.format != encoding::messagepack))
    return caors::unexpected{error::unsupported};
  if (guid(v, 40) != id || guid(v, 56) != target.type.value() || u32(v, 32) != target.profile ||
      u32(v, 24) != (target.format == encoding::json ? 1u : 2u))
    return caors::unexpected{error::wrong_target};
  const auto metadata = u64(v, 88), table = u64(v, 96);
  if (u64(v, 80) != 112 || metadata > v.size() - 112 || count > 256 ||
      table != 112 + metadata + count * 48 || table > v.size() || v.size() - table < 72)
    return caors::unexpected{error::bounds};
  const auto block = v.subspan(static_cast<std::size_t>(table), 72);
  if (u32(block, 0) != 1 || u32(block, 4) != 1 || u32(block, 8) || u32(block, 12))
    return caors::unexpected{error::unsupported};
  const auto offset = u64(block, 16), length = u64(block, 24);
  if (offset < table + 72 || offset > v.size() || !length || length != v.size() - offset ||
      length != u64(block, 32))
    return caors::unexpected{error::bounds};
  const auto data = v.subspan(static_cast<std::size_t>(offset));
  if (*caors::sha256(v) != target.expected->physical || *caors::sha256(data) != digest(block, 40))
    return caors::unexpected{error::corrupt};
  // 固定逻辑版本、类型、Schema 与编码、元数据长度与内容、块身份、逻辑长度与摘要。
  caors::sha256_hasher logical;
  const std::string_view domain = version == 1 ? "GNL1" : "GNL2";
  for (auto part :
       {std::as_bytes(std::span{domain}), v.subspan(56, 16), v.subspan(20, 12), v.subspan(88, 8),
        v.subspan(112, static_cast<std::size_t>(metadata)), v.subspan(36, version == 2 ? 4 : 0),
        v.subspan(static_cast<std::size_t>(112 + metadata), count * 48), block.first(8),
        block.subspan(32)})
    if (logical.update(part).failed())
      return caors::unexpected{error::bounds};
  if (logical.digest() != target.expected->logical)
    return caors::unexpected{error::corrupt};
  std::vector<dependency> deps;
  for (std::uint32_t i = 0; i < count; ++i) {
    auto row = v.subspan(static_cast<std::size_t>(112 + metadata) + i * 48, 48);
    deps.push_back({{guid(row, 0), u32(row, 32)},
                    caors::stable_type_id{guid(row, 16)},
                    requirement(u32(row, 36)),
                    binding(u32(row, 40)),
                    stage(u32(row, 44))});
  }
  if (!valid_dependencies(deps))
    return caors::unexpected{error::invalid};
  return artifact{*file.slice(112, static_cast<std::size_t>(metadata)),
                  *file.slice(static_cast<std::size_t>(offset), data.size()), std::move(deps)};
}

result<index> read_index(const io::bytes& bytes, const caors::sha256_digest& trusted) {
  auto v = bytes.view();
  if (v.size() < 24 || v.size() > (4u << 20))
    return caors::unexpected{error::bounds};
  if (*caors::sha256(v) != trusted || std::memcmp(v.data(), "GNIX", 4) != 0)
    return caors::unexpected{error::corrupt};
  if (u32(v, 4) != 1 || u32(v, 20))
    return caors::unexpected{error::unsupported};
  index candidate{u64(v, 8), {}};
  const auto count = u32(v, 16);
  if (!candidate.generation || count > 16384)
    return caors::unexpected{error::invalid};
  v = v.subspan(24);
  for (std::uint32_t i = 0; i < count; ++i) {
    if (v.size() < 128)
      return caors::unexpected{error::bounds};
    const auto size = u64(v, 48);
    const auto n = u32(v, 120);
    if (size < min_file || size > max_file || !n || n > 4096 || n > v.size() - 128)
      return caors::unexpected{error::bounds};
    if (u32(v, 124) || (u32(v, 44) != 1 && u32(v, 44) != 2))
      return caors::unexpected{error::unsupported};
    const auto id = guid(v, 0);
    const auto profile = u32(v, 40);
    const std::string path(reinterpret_cast<const char*>(v.data() + 128), n);
    auto parsed = vfs_path::parse(path);
    if (!id || !guid(v, 16) || !u64(v, 32) || !parsed || parsed->path().empty() ||
        parsed->string() != path)
      return caors::unexpected{error::invalid};
    source row{caors::stable_type_id{guid(v, 16)},
               u64(v, 32),
               path,
               static_cast<std::size_t>(size),
               u32(v, 44) == 1 ? encoding::json : encoding::messagepack,
               profile,
               hashes{digest(v, 56), digest(v, 88)}};
    if (!candidate.rows.emplace(key{id, profile}, std::move(row)).second)
      return caors::unexpected{error::invalid};
    v = v.subspan(128 + n);
  }
  if (!v.empty())
    return caors::unexpected{error::bounds};
  return candidate;
}

// GNPK 1 的固定头为 64 字节，每个 128 字节条目指向一个独立校验的单块 GNLA。
// 先验证可信前缀，再解释其中的注册表摘要和局部条目编号。
caors::task<result<package_ref>>
package::open_async(io::file_handle file, package_descriptor descriptor, io::bytes registry) {
  constexpr std::size_t header = 64, stride = 128;
  const auto length = descriptor.index_size;
  if (!file.size() || *file.size() != descriptor.size || length < header ||
      length > descriptor.size || length > header + 16384 * stride || (length - header) % stride)
    co_return caors::unexpected{error::bounds};
  auto bytes = co_await file.read_at_async(0, length);
  if (!bytes)
    co_return caors::unexpected{error::read};
  auto v = bytes->view();
  if (v.size() != length || *caors::sha256(v) != descriptor.index_digest ||
      std::memcmp(v.data(), "GNPK", 4) != 0)
    co_return caors::unexpected{error::corrupt};
  if (u32(v, 4) != 1 || u32(v, 20))
    co_return caors::unexpected{error::unsupported};
  const auto count = u32(v, 16);
  if (u64(v, 8) != descriptor.size || count != (length - header) / stride || u64(v, 24) != length)
    co_return caors::unexpected{error::bounds};
  auto parsed = read_index(registry, digest(v, 32));
  if (!parsed)
    co_return caors::unexpected{parsed.error()};
  if (parsed->rows.size() != count)
    co_return caors::unexpected{error::wrong_target};
  package candidate{std::move(*parsed)};
  std::uint64_t end = length;
  for (std::uint32_t i = 0; i < count; ++i) {
    const auto row = v.subspan(header + i * stride, stride);
    const key k{guid(row, 0), u32(row, 32)};
    const auto found = candidate.registry_.rows.find(k);
    if (found == candidate.registry_.rows.end())
      co_return caors::unexpected{error::wrong_target};
    const auto& target = found->second;
    if (u32(row, 36) != 1 || u32(row, 120) || u32(row, 124))
      co_return caors::unexpected{error::unsupported};
    const auto offset = u64(row, 40), size = u64(row, 48);
    if (offset < end || offset > descriptor.size || size > descriptor.size - offset ||
        size != target.limit)
      co_return caors::unexpected{error::bounds};
    if (target.path != "package://" + std::to_string(i) || target.type.value() != guid(row, 16) ||
        target.expected->logical != digest(row, 56) || target.expected->physical != digest(row, 88))
      co_return caors::unexpected{error::wrong_target};
    auto range = file.subrange(offset, size);
    if (!range)
      co_return caors::unexpected{error::read};
    if (!candidate.files_.emplace(k, std::move(*range)).second)
      co_return caors::unexpected{error::invalid};
    end = offset + size;
  }
  if (end != descriptor.size)
    co_return caors::unexpected{error::bounds};
  co_return std::make_shared<const package>(std::move(candidate));
}
}
