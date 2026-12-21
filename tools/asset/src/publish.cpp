// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "publish.h"
#include <fstream>
namespace gneiss::asset::tools {
namespace fs = std::filesystem;
std::optional<std::string> read_input(const fs::path& path, std::size_t limit) {
  std::ifstream file(path, std::ios::binary | std::ios::ate);
  if (!file || file.tellg() < 0 || static_cast<std::uint64_t>(file.tellg()) > limit)
    return {};
  std::string bytes(static_cast<std::size_t>(file.tellg()), '\0');
  file.seekg(0);
  if (!file.read(bytes.data(), static_cast<std::streamsize>(bytes.size())) || file.peek() != EOF)
    return {};
  return bytes;
}
static std::string hex(const caors::sha256_digest& digest) {
  std::string text;
  for (auto v : digest) {
    auto n = std::to_integer<unsigned>(v);
    constexpr std::string_view alphabet = "0123456789abcdef";
    text += alphabet[n >> 4];
    text += alphabet[n & 15];
  }
  return text;
}
static bool write(const fs::path& file, std::span<const std::byte> data) {
  std::ofstream stream(file, std::ios::binary);
  stream.write(reinterpret_cast<const char*>(data.data()),
               static_cast<std::streamsize>(data.size()));
  stream.close();
  auto verify = read_input(file, data.size());
  return stream && verify &&
         *caors::sha256(std::as_bytes(std::span{*verify})) == *caors::sha256(data);
}
caors::sha256_digest digest(const std::string& input) {
  return *caors::sha256(std::as_bytes(std::span{input}));
}
bool unchanged(std::span<const captured> inputs) {
  for (auto& in : inputs) {
    auto source = read_input(in.path, 16u << 20);
    if (!source || digest(*source) != in.source)
      return false;
    if (!in.metadata)
      continue;
    auto meta = in.path;
    meta += ".meta";
    auto metadata = read_input(meta, 1u << 20);
    if (!metadata || digest(*metadata) != *in.metadata || fs::exists(meta.string() + ".pending"))
      return false;
  }
  return true;
}
bool publish(const fs::path& destination, const bundle& bundle, std::span<const captured> inputs,
             std::size_t per_file) {
  if (fs::exists(destination) || destination.filename().empty())
    return false;
  auto nonce = caors::guid::v4();
  if (!nonce)
    return false;
  auto pending = destination.parent_path() / (".cook-" + nonce->string());
  if (!fs::create_directory(pending))
    return false;
  for (const auto& [k, entry] : bundle.products) {
    auto file = k.first.string() + "-" + std::to_string(k.second) + ".gnla";
    if (!write(pending / file, entry->loose.view()))
      return false;
  }
  if (!write(pending / "loose.gnix", bundle.loose_index.view()) ||
      !write(pending / "packed.gnix", bundle.packed_index.view()) ||
      !write(pending / "assets.gnpk", bundle.packed.view()))
    return false;
  auto& d = bundle.descriptor;
  auto manifest = "GNBUILD1\n" + hex(*caors::sha256(bundle.loose_index.view())) + "\n" +
                  std::to_string(d.size) + " " + std::to_string(d.index_size) + " " +
                  hex(d.index_digest) + " " + hex(*caors::sha256(bundle.packed.view())) + "\n";
  if (per_file) {
    auto set = split_packages(bundle, per_file);
    if (!set || !write(pending / "assets.gnms", set->manifest.view()))
      return false;
    for (std::size_t i = 0; i < set->files.size(); ++i)
      if (!write(pending / ("part-" + std::to_string(i) + ".gnpk"), set->files[i].view()))
        return false;
    manifest += "GNMS1 " + std::to_string(set->files.size()) + " " +
                hex(*caors::sha256(set->manifest.view())) + "\n";
  }
  if (!write(pending / "manifest.txt", std::as_bytes(std::span{manifest})))
    return false;
  if (!unchanged(inputs))
    return false;
  if (fs::exists(fs::symlink_status(destination)))
    return false;
  fs::rename(pending, destination);
  return true;
}
}
