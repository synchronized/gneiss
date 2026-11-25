// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors
#include <algorithm>
#include <array>
#include <cstdlib>
#include <fstream>
#include <gneiss/engine/asset/ref.hpp>
#include <gneiss/engine/asset/type_guids.hpp>
#include <gneiss/engine/core/serialization/json.hpp>
#include <gneiss/engine/resource/texture.hpp>
#include <gneiss/tooling/build/loose_build.hpp>
#include <gneiss/tooling/import/asset_sidecar.hpp>
#include <yyjson.h>

namespace gneiss::tooling {
namespace {
namespace fs = std::filesystem;
std::string diagnostic(const fs::path& path, std::string_view text) {
  const auto utf8 = path.generic_u8string();
  return std::string(utf8.begin(), utf8.end()) + "：" + std::string(text);
}

// 独占的暂存目录同时只含一个封闭文件；失败只清理本次创建的路径。
struct staging_area {
  fs::path directory;
  fs::path file;
  ~staging_area() {
    std::error_code ignored;
    fs::remove(file, ignored);
    fs::remove(directory, ignored);
  }
};
result<asset::loose_object, std::string> hash_file(const fs::path& source, std::ostream* copy) {
  std::ifstream input(source, std::ios::binary);
  if (!input)
    return diagnostic(source, "打开文件失败");
  sha256_builder sha;
  std::uint64_t size{};
  std::array<char, 64 * 1024> buffer;
  while (input) {
    input.read(buffer.data(), buffer.size());
    const auto n = input.gcount();
    if (copy && !copy->write(buffer.data(), n))
      return diagnostic(source, "写入临时文件失败");
    const auto slice = std::span{buffer}.first(static_cast<std::size_t>(n));
    sha.update(std::as_bytes(slice));
    size += slice.size();
  }
  if (!input.eof() || input.bad())
    return diagnostic(source, "读取文件失败");
  return asset::loose_object{size, sha.digest()};
}

result<void, std::string> publish_object(const fs::path& output, const fs::path& staged,
                                         const asset::loose_object& object) {
  const auto target = output / object.path();
  std::error_code ec;
  fs::create_hard_link(staged, target, ec);
  if (ec) {
    if (ec != std::errc::file_exists || !fs::is_regular_file(fs::symlink_status(target, ec)))
      return diagnostic(target, "发布不可变对象失败");
    auto existing = hash_file(target, nullptr);
    if (!existing || existing->digest != object.digest || existing->size != object.size)
      return diagnostic(target, "已有对象的大小或摘要不匹配");
  }
  // 复用暂存路径前先解除链接；直接截断会改写已发布的对象。
  if (!fs::remove(staged, ec))
    return diagnostic(staged, "解除临时链接失败");
  return {};
}

bool write_file(const fs::path& path, std::span<const std::byte> bytes) {
  std::ofstream stream(path, std::ios::binary);
  stream.write(reinterpret_cast<const char*>(bytes.data()),
               static_cast<std::streamsize>(bytes.size()));
  stream.close();
  return stream.good();
}

// 从已暂存的同一版本解码有类型的槽位，再通过引用能力读取。参数等其他字段归材质解码器。
result<std::vector<guid>, std::string> material_dependencies(const fs::path& staged) {
  std::ifstream stream(staged, std::ios::binary);
  std::string text(std::istreambuf_iterator<char>{stream}, {});
  if (!stream.is_open() || stream.bad())
    return std::string{"无法读取已暂存材质"};
  std::unique_ptr<yyjson_doc, decltype(&yyjson_doc_free)> document{
      yyjson_read(text.data(), text.size(), 0), yyjson_doc_free};
  auto* root = yyjson_doc_get_root(document.get());
  if (!yyjson_is_obj(root))
    return std::string{"材质必须是 JSON 对象"};
  if (yyjson_obj_get(root, "texture_uris"))
    return std::string{"loose 材质需要 textures 中的纹理 GUID，不能使用 texture_uris"};
  yyjson_val* slots = nullptr;
  auto iter = yyjson_obj_iter_with(root);
  while (auto* key = yyjson_obj_iter_next(&iter)) {
    if (std::string_view{yyjson_get_str(key), yyjson_get_len(key)} == "textures") {
      if (slots)
        return std::string{"重复的 textures 字段"};
      slots = yyjson_obj_iter_get_val(key);
    }
  }
  if (!slots)
    return std::vector<guid>{};
  using slot = asset::ref<texture>;
  using slots_type = std::array<slot, 5>;
  if (!yyjson_is_arr(slots) || yyjson_arr_size(slots) != std::tuple_size_v<slots_type>)
    return std::string{"textures 必须包含五个纹理槽位"};
  std::size_t length{};
  std::unique_ptr<char, decltype(&std::free)> serialized{yyjson_val_write(slots, 0, &length),
                                                         std::free};
  if (!serialized)
    return std::string{"读取 textures 失败"};
  const auto values =
      serialization::json::decode<slots_type>(std::string_view{serialized.get(), length});
  if (!values)
    return std::string{"textures 槽位必须为 GUID 或 null"};
  std::vector<guid> dependencies;
  const auto facade = meta::resolve<slot>().capability<asset::cap::reference>();
  for (const auto& field : *values) {
    const auto bound = facade.bind(meta::view(field));
    if (!bound)
      return std::string{"无法访问纹理引用"};
    const auto id = bound->get();
    if (!id)
      return std::string{"无法读取纹理引用"};
    if (!id->is_nil())
      dependencies.push_back(*id);
  }
  std::ranges::sort(dependencies);
  dependencies.erase(std::unique(dependencies.begin(), dependencies.end()), dependencies.end());
  return dependencies;
}
}

result<asset::loose_object, std::string> build_loose_assets(const fs::path& source,
                                                            const fs::path& output) {
  const auto sources = scan_asset_sources(source);
  if (!sources)
    return sources.error();
  std::error_code ec;
  fs::create_directories(output / "objects", ec);
  if (ec)
    return diagnostic(output, "创建输出目录失败");
  guid nonce;
  try {
    nonce = guid::generate();
  } catch (const std::exception&) {
    return diagnostic(output, "无法分配临时目录名");
  }
  const auto directory = output / (".build-" + nonce.string());
  if (!fs::create_directory(directory, ec))
    return diagnostic(directory, "创建暂存目录失败");
  const staging_area staging{directory, directory / "staged"};
  std::vector<asset::loose_entry> entries;
  entries.reserve(sources->size());
  for (const auto& [id, item] : *sources) {
    std::ofstream staged(staging.file, std::ios::binary);
    auto object = hash_file(source / item.path, &staged);
    staged.close();
    if (!object)
      return object.error();
    if (!staged || object->size == 0)
      return diagnostic(item.path, "空源文件或暂存写入失败");
    std::vector<guid> required;
    if (item.encoding == asset::loose_encoding::material_json) {
      auto refs = material_dependencies(staging.file);
      if (!refs)
        return diagnostic(item.path, refs.error());
      required = std::move(*refs);
      for (const auto target : required) {
        const auto found = sources->find(target);
        if (found == sources->end())
          return diagnostic(item.path, "纹理身份未登记：" + target.string());
        if (found->second.encoding == asset::loose_encoding::material_json)
          return diagnostic(item.path, "引用目标不是纹理：" + target.string());
      }
    }
    const auto published = publish_object(output, staging.file, *object);
    if (!published)
      return published.error();
    const auto type = item.encoding == asset::loose_encoding::material_json
                          ? asset::material_type_guid
                          : asset::texture_type_guid;
    entries.push_back({id, type, 1, item.encoding, *object, std::move(required)});
  }
  const auto bytes = asset::encode_loose_registry(entries);
  if (!bytes || !write_file(staging.file, *bytes))
    return diagnostic(staging.file, "索引编码或写入失败");
  asset::loose_object registry{bytes->size(), sha256(*bytes)};
  const auto published = publish_object(output, staging.file, registry);
  if (!published)
    return published.error();
  const auto manifest = asset::encode_loose_manifest(registry);
  if (!write_file(staging.file, std::as_bytes(std::span{manifest})))
    return diagnostic(staging.file, "写入 Manifest 失败");
  fs::rename(staging.file, output / "manifest.json", ec);
  if (ec)
    return diagnostic(output, "替换 Manifest 失败：" + ec.message());
  return registry;
}
}
