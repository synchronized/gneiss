// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "writer.h"
#include "media_import.h"
#include <algorithm>
#ifdef GNEISS_DEFLATE
#include <miniz.h>
#endif

namespace gneiss::asset::tools {
namespace {
struct buffer {
  std::vector<std::byte> data;
  void u32(std::uint32_t v) {
    for (unsigned i = 0; i < 4; ++i)
      data.push_back(std::byte((v >> (8 * i)) & 255));
  }
  void u64(std::uint64_t v) {
    u32(static_cast<std::uint32_t>(v));
    u32(static_cast<std::uint32_t>(v >> 32));
  }
  void bytes(std::span<const std::byte> v) { data.insert(data.end(), v.begin(), v.end()); }
  void text(std::string_view v) { bytes(std::as_bytes(std::span{v})); }
  void id(caors::guid guid) { bytes(std::as_bytes(std::span{guid.bytes()})); }
  void deps(std::span<const dependency> list) {
    for (auto& dep : list) {
      id(dep.target.first);
      id(dep.type.value());
      u32(dep.target.second);
      u32(static_cast<std::uint32_t>(dep.need));
      u32(static_cast<std::uint32_t>(dep.ownership));
      u32(static_cast<std::uint32_t>(dep.when));
    }
  }
  caors::sha256_digest hash() const { return *caors::sha256(data); }
  io::bytes freeze() const { return io::bytes::copy(data); }
};
std::uint32_t code(encoding format) { return format == encoding::json ? 1u : 2u; }
}
caors::sha256_digest fingerprint(const source_input& input, const recipe& settings,
                                 caors::stable_type_id type, std::span<const dependency> ordered,
                                 std::span<const caors::sha256_digest> pinned) {
  buffer out;
  out.text("gneiss-data-v1/" GNEISS_TOOL_FINGERPRINT);
  out.id(type.value());
  out.id(input.source_id);
  out.id(input.asset_id);
  out.u32(settings.target.id);
  out.u32(settings.importer.require_geometry ? 1 : 0);
  out.u32(code(settings.compiler.format));
  out.u32(settings.compiler.deflate ? 1u : 0u);
  if (input.group) {
    out.text("glb-group-v1");
    out.bytes(input.group->source_digest);
    out.bytes(input.group->metadata_digest);
  } else
    out.bytes(*caors::sha256(std::as_bytes(std::span{input.json})));
  out.u32(static_cast<std::uint32_t>(input.composition.size()));
  for (const auto& [id, digest] : input.composition) {
    out.id(id);
    out.bytes(digest);
  }
  out.u32(static_cast<std::uint32_t>(ordered.size()));
  out.deps(ordered);
  for (auto& digest : pinned)
    out.bytes(digest);
  return out.hash();
}
outcome<product_ref> write_loose(const logical_artifact& scene, caors::sha256_digest signature) {
  const auto payload = scene.payload.view();
  if (!scene.type || !scene.identity.first || payload.empty() ||
      !valid_dependencies(scene.dependencies) ||
      (scene.format != encoding::json && scene.format != encoding::messagepack))
    return caors::unexpected{problem::invalid_input};
  const auto count = static_cast<std::uint32_t>(scene.dependencies.size());
  const bool streamed = !scene.chunks.empty();
  if (scene.chunks.size() > 16 || (streamed && payload.size() > 4096))
    return caors::unexpected{problem::oversized};
  auto meta = streamed ? payload : payload.first(0);
  auto n = streamed ? static_cast<std::uint32_t>(scene.chunks.size()) : 1u;
  const auto table = 112u + 48u * count + meta.size();
  const auto offset = table + 72u * n;
  buffer logical, rows, body;
  logical.text(streamed ? "GNL3" : "GNL2");
  logical.id(scene.type.value());
  logical.u32(1);
  logical.u32(code(scene.format));
  logical.u32(1);
  logical.u64(meta.size());
  logical.bytes(meta);
  logical.u32(count);
  logical.deps(scene.dependencies);
  if (streamed)
    logical.u32(n);
  for (std::uint32_t i = 0; i < n; ++i) {
    auto usage = streamed ? scene.chunks[i].usage : semantic::record;
    auto data = streamed ? scene.chunks[i].bytes.view() : scene.payload.view();
    if (data.empty() || data.size() > (64u << 20))
      return caors::unexpected{problem::oversized};
    const auto digest = *caors::sha256(data);
    auto stored = data;
#ifndef GNEISS_DEFLATE
    if (scene.deflate)
      return caors::unexpected{problem::invalid_input};
#else
    std::vector<std::byte> compressed;
    if (scene.deflate) {
      compressed.resize(data.size() + data.size() / 8 + 128);
      const auto written = tdefl_compress_mem_to_mem(
          compressed.data(), compressed.size(), data.data(), data.size(),
          static_cast<int>(TDEFL_DEFAULT_MAX_PROBES) | static_cast<int>(TDEFL_WRITE_ZLIB_HEADER));
      if (!written || written > (64u << 20) - offset)
        return caors::unexpected{problem::invalid_output};
      stored = std::span<const std::byte>{compressed}.first(written);
    }
#endif
    if (stored.size() > (64u << 20) - offset - body.data.size())
      return caors::unexpected{problem::oversized};
    for (auto* dst : {&rows, &logical}) {
      dst->u32(i + 1);
      dst->u32(static_cast<std::uint32_t>(usage));
      if (dst == &rows) {
        dst->u32(scene.deflate ? 1u : 0u);
        dst->u32(0);
        dst->u64(offset + body.data.size());
        dst->u64(stored.size());
      }
      dst->u64(data.size());
      dst->bytes(digest);
    }
    body.bytes(stored);
  }
  buffer out;
  out.text("GNLA");
  out.u32(streamed ? 3u : 2u);
  out.u32(112);
  out.u64(0);
  out.u32(1);
  out.u32(code(scene.format));
  out.u32(1);
  out.u32(scene.identity.second);
  out.u32(count);
  out.id(scene.identity.first);
  out.id(scene.type.value());
  out.u64(offset + body.data.size());
  out.u64(112);
  out.u64(meta.size());
  out.u64(table);
  out.u32(n);
  out.u32(0);
  out.bytes(meta);
  out.deps(scene.dependencies);
  out.bytes(rows.data);
  out.bytes(body.data);
  return std::make_shared<const product>(scene.type, out.freeze(),
                                         hashes{out.hash(), logical.hash()}, signature);
}

namespace {
outcome<bundle> pack_part(std::map<key, product_ref> products, encoding format,
                          std::uint64_t revision, const std::map<key, product_ref>& all) {
  if (!revision || products.empty() || products.size() > 16384)
    return caors::unexpected{problem::invalid_input};
  const auto count = static_cast<std::uint32_t>(products.size());
  const auto length = 64u + 128u * count;
  std::size_t total = length;
  buffer loose, packed;
  for (auto* index : {&loose, &packed}) {
    index->text("GNIX");
    index->u32(1);
    index->u64(revision);
    index->u32(count);
    index->u32(0);
  }
  caors::memory_budget decode_budget{128u << 20};
  std::size_t number = 0;
  for (auto& [k, entry] : products) {
    if (!entry || entry->loose.view().size() > (256u << 20) - total)
      return caors::unexpected{problem::oversized};
    const auto n = entry->loose.view().size();
    total += n;
    const auto file = "res://" + k.first.string() + "-" + std::to_string(k.second) + ".gnla";
    source target{entry->type, revision, file, n, format, k.second, entry->digests};
    auto checked = read_loose(entry->loose, k.first, target, &decode_budget);
    if (!checked)
      return caors::unexpected{problem::invalid_output};
    for (auto& dep : checked->dependencies)
      if (dep.need == requirement::required && (!all.contains(dep.target) || !all.at(dep.target) ||
                                                all.at(dep.target)->type != dep.type))
        return caors::unexpected{problem::missing_port};
    auto row = [&](buffer& index, const std::string& path) {
      index.id(k.first);
      index.id(entry->type.value());
      index.u64(revision);
      index.u32(k.second);
      index.u32(code(format));
      index.u64(n);
      index.bytes(entry->digests.physical);
      index.bytes(entry->digests.logical);
      index.u32(static_cast<std::uint32_t>(path.size()));
      index.u32(0);
      index.text(path);
    };
    row(loose, file);
    row(packed, "package://" + std::to_string(number++));
  }
  auto a = loose.freeze(), b = packed.freeze();
  if (!read_index(a, loose.hash()) || !read_index(b, packed.hash()))
    return caors::unexpected{problem::invalid_output};
  buffer package;
  package.data.reserve(total);
  package.text("GNPK");
  package.u32(1);
  package.u64(total);
  package.u32(count);
  package.u32(0);
  package.u64(length);
  package.bytes(packed.hash());
  std::size_t offset = length;
  for (auto& [k, entry] : products) {
    package.id(k.first);
    package.id(entry->type.value());
    package.u32(k.second);
    package.u32(1);
    package.u64(offset);
    package.u64(entry->loose.view().size());
    package.bytes(entry->digests.logical);
    package.bytes(entry->digests.physical);
    package.u64(0);
    offset += entry->loose.view().size();
  }
  package_descriptor descriptor{total, length, package.hash()};
  for (auto& [k, entry] : products)
    package.bytes(entry->loose.view());
  return bundle{std::move(products), std::move(a), std::move(b), package.freeze(), descriptor};
}
}
outcome<bundle> pack(std::map<key, product_ref> products, encoding format, std::uint64_t revision) {
  return pack_part(products, format, revision, products);
}
outcome<package_set> split_packages(const bundle& built, std::size_t per_file) {
  const auto& all = built.products;
  if (!per_file || all.empty() || all.size() > 16384)
    return caors::unexpected{problem::invalid_input};
  auto count = 1 + (all.size() - 1) / per_file;
  if (count > 256)
    return caors::unexpected{problem::oversized};
  // 先用原包描述验证 GNPK 前部索引，再用包头绑定的摘要读取 GNIX。
  const auto package = built.packed.view();
  const auto length = 64u + 128u * all.size();
  if (built.descriptor.size != package.size() || built.descriptor.index_size != length ||
      package.size() < length || package.size() > (256u << 20) ||
      *caors::sha256(package.first(length)) != built.descriptor.index_digest)
    return caors::unexpected{problem::invalid_output};
  caors::sha256_digest registry{};
  std::copy_n(package.begin() + 32, registry.size(), registry.begin());
  auto parsed = read_index(built.packed_index, registry);
  if (!parsed || parsed->rows.size() != all.size())
    return caors::unexpected{problem::invalid_output};
  const auto format = parsed->rows.begin()->second.format;
  buffer manifest;
  manifest.text("GNMS");
  manifest.u32(1);
  manifest.u64(parsed->generation);
  manifest.u32(static_cast<std::uint32_t>(count));
  manifest.u32(0);
  package_set output;
  std::size_t ordinal = 0;
  auto it = all.begin();
  while (it != all.end()) {
    std::map<key, product_ref> group;
    for (; it != all.end() && group.size() < per_file; ++it, ++ordinal) {
      auto found = parsed->rows.find(it->first);
      if (!it->second || found == parsed->rows.end() || found->second.format != format ||
          found->second.limit != it->second->loose.view().size() ||
          found->second.path != "package://" + std::to_string(ordinal) ||
          found->second.revision != parsed->generation ||
          found->second.expected != it->second->digests || found->second.type != it->second->type)
        return caors::unexpected{problem::invalid_output};
      group.insert(*it);
    }
    auto part = pack_part(std::move(group), format, parsed->generation, all);
    if (!part)
      return caors::unexpected{part.error()};
    manifest.u64(part->descriptor.size);
    manifest.u64(part->descriptor.index_size);
    manifest.bytes(part->descriptor.index_digest);
    manifest.u64(part->packed_index.view().size());
    manifest.bytes(part->packed_index.view());
    output.files.push_back(std::move(part->packed));
  }
  output.manifest = manifest.freeze();
  return output;
}
}
