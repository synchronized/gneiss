// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include <cstring>
#include <gneiss/infrastructure/asset/artifact.h>
#include <set>
#ifdef GNEISS_DEFLATE
#include <miniz.h>
#endif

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
result<io::bytes> inflate_block(view input, std::size_t length, caors::memory_budget* budget) {
#ifdef GNEISS_DEFLATE
  if (!budget)
    return caors::unexpected{error::budget};
  // 同时覆盖解压临时区、解码状态和最终共享缓冲，任何一项失败都不进入解压。
  auto scratch = budget->try_reserve(length + sizeof(tinfl_decompressor));
  caors::byte_buffer output(*budget);
  if (!scratch || !output.try_reserve(length))
    return caors::unexpected{error::budget};
  std::vector<std::byte> tmp(length);
  tinfl_decompressor state{};
  tinfl_init(&state);
  auto size = input.size(), written = length;
  auto* dst = reinterpret_cast<mz_uint8*>(tmp.data());
  auto status = tinfl_decompress(
      &state, reinterpret_cast<const mz_uint8*>(input.data()), &size, dst, dst, &written,
      TINFL_FLAG_PARSE_ZLIB_HEADER | TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF);
  if (status != TINFL_STATUS_DONE || size != input.size() || written != length)
    return caors::unexpected{error::corrupt};
  output.append(tmp);
  auto frozen = std::move(output).freeze();
  if (!frozen)
    return caors::unexpected{error::budget};
  return std::move(*frozen);
#else
  (void)input;
  (void)length;
  (void)budget;
  return caors::unexpected{error::unsupported};
#endif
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
namespace {
result<std::vector<dependency>> dependencies(view v, std::uint32_t count, std::uint64_t metadata) {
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
  return deps;
}
}
result<std::size_t> prefix_size(view v, std::size_t limit) {
  if (v.size() < 112 || limit > max_file || limit != u64(v, 72) || u64(v, 80) != 112)
    return caors::unexpected{error::bounds};
  if (std::memcmp(v.data(), "GNLA", 4) || u32(v, 4) != 3 || u32(v, 8) != 112 || u64(v, 12) ||
      u32(v, 20) != 1 || u32(v, 28) != 1 || u32(v, 108))
    return caors::unexpected{error::unsupported};
  const auto n = u32(v, 104), count = u32(v, 36);
  auto meta = u64(v, 88), table = u64(v, 96);
  if (!n || n > 16 || count > 256 || !meta || meta > 4096 || table != 112 + meta + 48 * count ||
      table + 72 * n >= limit)
    return caors::unexpected{error::bounds};
  return static_cast<std::size_t>(table + 72 * n);
}
result<stream_header> read_prefix(view v, caors::guid id, const source& target) {
  auto size = prefix_size(v, target.limit);
  if (!size || *size != v.size())
    return caors::unexpected{error::bounds};
  if (!target.expected || !id || !target.type || guid(v, 40) != id ||
      guid(v, 56) != target.type.value() || u32(v, 32) != target.profile ||
      u32(v, 24) != (target.format == encoding::json ? 1u : 2u))
    return caors::unexpected{error::wrong_target};
  const auto meta = static_cast<std::size_t>(u64(v, 88));
  const auto count = u32(v, 36), n = u32(v, 104);
  caors::sha256_hasher logical;
  const std::string_view domain = "GNL3";
  for (auto piece : {std::as_bytes(std::span{domain}), v.subspan(56, 16), v.subspan(20, 12),
                     v.subspan(88, 8), v.subspan(112, meta), v.subspan(36, 4),
                     v.subspan(112 + meta, 48 * count), v.subspan(104, 4)})
    if (logical.update(piece).failed())
      return caors::unexpected{error::bounds};
  std::size_t offset = v.size();
  std::vector<stream_part> parts;
  parts.reserve(n);
  for (std::uint32_t i = 0; i < n; ++i) {
    auto row = v.subspan(112 + meta + 48 * count + 72 * i, 72);
    const auto codec = u32(row, 8);
    auto stored = u64(row, 24), decoded = u64(row, 32);
    if (u32(row, 0) != i + 1 || u32(row, 12) || codec > 1)
      return caors::unexpected{error::unsupported};
    if (u64(row, 16) != offset || !stored || stored > target.limit - offset || !decoded ||
        decoded > max_file || (!codec && stored != decoded))
      return caors::unexpected{error::bounds};
    if (logical.update(row.first(8)).failed() || logical.update(row.subspan(32)).failed())
      return caors::unexpected{error::bounds};
    parts.push_back({i + 1, semantic(u32(row, 4)), codec, offset, static_cast<std::size_t>(stored),
                     static_cast<std::size_t>(decoded), digest(row, 40)});
    offset += parts.back().stored;
  }
  if (offset != target.limit || logical.digest() != target.expected->logical)
    return caors::unexpected{error::corrupt};
  auto deps = dependencies(v, count, meta);
  if (!deps)
    return caors::unexpected{deps.error()};
  return stream_header{io::bytes::copy(v.subspan(112, meta)), std::move(*deps), std::move(parts)};
}
result<artifact> decode_part(const io::bytes& input, const stream_part& part,
                             caors::memory_budget* budget) {
  if (input.view().size() != part.stored || !part.decoded || part.decoded > max_file ||
      part.codec > 1)
    return caors::unexpected{error::bounds};
  io::bytes payload = input;
  if (part.codec) {
    auto decoded = inflate_block(input.view(), part.decoded, budget);
    if (!decoded)
      return caors::unexpected{decoded.error()};
    payload = std::move(*decoded);
  }
  if (payload.view().size() != part.decoded || *caors::sha256(payload.view()) != part.digest ||
      (part.validate && !part.validate(payload.view(), part.bound)))
    return caors::unexpected{error::corrupt};
  return artifact{{}, std::move(payload), {}, part.codec != 0};
}
result<artifact> read_loose(const io::bytes& file, caors::guid id, const source& target,
                            caors::memory_budget* decode_budget) {
  const auto v = file.view();
  if (!target.expected || !id || !target.type.value())
    return caors::unexpected{error::invalid};
  if (v.size() < min_file || v.size() > max_file || v.size() != target.limit ||
      u64(v, 72) != v.size())
    return caors::unexpected{error::bounds};
  if (std::memcmp(v.data(), "GNLA", 4) != 0)
    return caors::unexpected{error::corrupt};
  const auto version = u32(v, 4), count = u32(v, 36);
  // 完整文件校验用于打包。运行时通过固定文件读取前缀和指定块。
  if (version == 3) {
    if (*caors::sha256(v) != target.expected->physical)
      return caors::unexpected{error::corrupt};
    auto size = prefix_size(v, target.limit);
    if (!size)
      return caors::unexpected{size.error()};
    auto header = read_prefix(v.first(*size), id, target);
    if (!header)
      return caors::unexpected{header.error()};
    for (auto& part : header->parts) {
      auto verified = decode_part(*file.slice(part.offset, part.stored), part, decode_budget);
      if (!verified)
        return caors::unexpected{verified.error()};
    }
    return artifact{std::move(header->metadata), {}, std::move(header->dependencies)};
  }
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
  const auto codec = u32(block, 8);
  const auto decoded = u64(block, 32);
  if (u32(block, 0) != 1 || u32(block, 4) != 1 || codec > 1 || (codec && version != 2) ||
      u32(block, 12))
    return caors::unexpected{error::unsupported};
  const auto offset = u64(block, 16), length = u64(block, 24);
  if (offset < table + 72 || offset > v.size() || !length || length != v.size() - offset ||
      !decoded || decoded > max_file || (!codec && length != decoded))
    return caors::unexpected{error::bounds};
  const auto data = v.subspan(static_cast<std::size_t>(offset));
  if (*caors::sha256(v) != target.expected->physical)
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
  auto deps = dependencies(v, count, metadata);
  if (!deps)
    return caors::unexpected{deps.error()};
  io::bytes payload;
  if (codec) {
    auto inflated = inflate_block(data, static_cast<std::size_t>(decoded), decode_budget);
    if (!inflated)
      return caors::unexpected{inflated.error()};
    payload = std::move(*inflated);
  } else
    payload = *file.slice(static_cast<std::size_t>(offset), data.size());
  if (*caors::sha256(payload.view()) != digest(block, 40))
    return caors::unexpected{error::corrupt};
  return artifact{*file.slice(112, static_cast<std::size_t>(metadata)), std::move(payload),
                  std::move(*deps), codec != 0};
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

// GNPK 1 的固定头为 64 字节，每个 128 字节条目指向一个独立校验的GNLA。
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

caors::task<result<package_ref>> package::open_set_async(io::bytes manifest,
                                                         caors::sha256_digest trusted,
                                                         std::vector<io::file_handle> files) {
  auto data = manifest.view();
  if (data.size() < 24 || data.size() > (8u << 20) || files.empty() || files.size() > 256)
    co_return caors::unexpected{error::bounds};
  if (*caors::sha256(data) != trusted || std::memcmp(data.data(), "GNMS", 4))
    co_return caors::unexpected{error::corrupt};
  if (u32(data, 4) != 1 || u32(data, 20))
    co_return caors::unexpected{error::unsupported};
  auto generation = u64(data, 8);
  if (!generation || u32(data, 16) != files.size())
    co_return caors::unexpected{error::wrong_target};
  package combined{index{generation, {}}};
  std::size_t offset = 24;
  for (auto& file : files) {
    if (data.size() - offset < 56)
      co_return caors::unexpected{error::bounds};
    auto row = data.subspan(offset, 56);
    offset += 56;
    auto length = u64(row, 48), prefix = u64(row, 8);
    if (length > data.size() - offset || length > (4u << 20) || prefix > 64 + 128 * 16384)
      co_return caors::unexpected{error::bounds};
    auto registry = manifest.slice(offset, static_cast<std::size_t>(length));
    offset += static_cast<std::size_t>(length);
    package_descriptor descriptor{u64(row, 0), static_cast<std::size_t>(prefix), digest(row, 16)};
    auto opened = co_await open_async(std::move(file), descriptor, std::move(*registry));
    if (!opened)
      co_return caors::unexpected{opened.error()};
    const auto& part = **opened;
    if (part.registry_.generation != generation || part.registry_.rows.empty())
      co_return caors::unexpected{error::wrong_target};
    if (part.registry_.rows.size() > 16384 - combined.registry_.rows.size())
      co_return caors::unexpected{error::bounds};
    for (auto& [k, location] : part.registry_.rows) {
      if (!combined.registry_.rows.emplace(k, location).second)
        co_return caors::unexpected{error::invalid};
      combined.files_.emplace(k, part.files_.at(k));
    }
  }
  if (offset != data.size())
    co_return caors::unexpected{error::bounds};
  co_return std::make_shared<const package>(std::move(combined));
}
}
