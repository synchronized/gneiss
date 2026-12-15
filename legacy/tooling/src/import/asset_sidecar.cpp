// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include <gneiss/tooling/import/asset_sidecar.hpp>

#include <yyjson.h>

#include <algorithm>
#include <fstream>
#include <memory>
#include <vector>

namespace gneiss::tooling {
namespace {
namespace fs = std::filesystem;

std::optional<asset::loose_encoding> encoding_for(const fs::path& source) {
  const auto filename = source.filename().u8string();
  if (filename.ends_with(u8".material.json"))
    return asset::loose_encoding::material_json;
  if (filename.ends_with(u8".png"))
    return asset::loose_encoding::png;
  if (filename.ends_with(u8".ktx2"))
    return asset::loose_encoding::ktx2;
  return {};
}
std::string_view importer_for(asset::loose_encoding encoding) {
  return encoding == asset::loose_encoding::material_json ? "material" : "texture";
}

fs::path sidecar_path(fs::path source) { return source += ".meta"; }

std::string path_text(const fs::path& path) {
  const auto utf8 = path.generic_u8string();
  return {utf8.begin(), utf8.end()};
}

std::string_view string_value(yyjson_val* value) {
  if (!yyjson_is_str(value))
    return {};
  return {yyjson_get_str(value), yyjson_get_len(value)};
}

// 首版两个导入器均无设置和子资产。字段数量与必需键一起检查也能拒绝重复键。
result<guid, std::string> read_identity(const fs::path& source, asset::loose_encoding encoding) {
  std::error_code ec;
  if (!fs::is_regular_file(fs::symlink_status(sidecar_path(source), ec)))
    return std::string{"缺少 Sidecar 或 Sidecar 不是常规文件"};
  std::ifstream input(sidecar_path(source), std::ios::binary);
  if (!input)
    return std::string{"缺少或无法读取 Sidecar"};
  std::string json(std::istreambuf_iterator<char>{input}, {});
  if (input.bad())
    return std::string{"读取 Sidecar 失败"};
  const std::unique_ptr<yyjson_doc, decltype(&yyjson_doc_free)> doc{
      yyjson_read(json.data(), json.size(), 0), yyjson_doc_free};
  auto* object = yyjson_doc_get_root(doc.get());
  if (!yyjson_is_obj(object) || yyjson_obj_size(object) != 5)
    return std::string{"Sidecar JSON 字段无效"};
  auto* version = yyjson_obj_get(object, "meta_version");
  if (!yyjson_is_uint(version) || yyjson_get_uint(version) != 1)
    return std::string{"不支持的 Sidecar 版本"};
  auto* importer = yyjson_obj_get(object, "importer");
  auto* settings_version = yyjson_obj_get(importer, "settings_version");
  if (!yyjson_is_obj(importer) || yyjson_obj_size(importer) != 2 ||
      string_value(yyjson_obj_get(importer, "id")) != importer_for(encoding) ||
      !yyjson_is_uint(settings_version) || yyjson_get_uint(settings_version) != 1)
    return std::string{"导入器类型或设置版本不匹配"};
  auto* settings = yyjson_obj_get(object, "settings");
  auto* children = yyjson_obj_get(object, "sub_assets");
  if (!yyjson_is_obj(settings) || yyjson_obj_size(settings) != 0 || !yyjson_is_arr(children) ||
      yyjson_arr_size(children) != 0)
    return std::string{"当前材质和纹理导入器仅支持空设置与空子资产列表"};
  auto id = guid::parse(string_value(yyjson_obj_get(object, "asset_id")));
  if (!id || id->is_nil())
    return std::string{"资产 GUID 无效"};
  return *id;
}
} // namespace

result<guid, std::string> register_asset_source(const fs::path& source) {
  const auto encoding = encoding_for(source);
  if (!encoding)
    return "无法识别资产类型：" + path_text(source);
  std::error_code ec;
  if (!fs::is_regular_file(fs::symlink_status(source, ec)))
    return "资产源文件不存在或不是常规文件：" + path_text(source);
  guid id;
  try {
    id = guid::generate();
  } catch (const std::exception&) {
    return std::string{"无法生成资产 GUID"};
  }
  const auto target = sidecar_path(source);
  const auto staging = source.parent_path() / (".gneiss-register-" + id.string());
  if (!fs::create_directory(staging, ec))
    return "无法创建 Sidecar 临时目录：" + path_text(staging);
  const auto staged = staging / "metadata";
  const auto published = [&] {
    std::ofstream stream(staged, std::ios::binary);
    stream << "{\n  \"meta_version\": 1,\n  \"asset_id\": \"" << id.string()
           << "\",\n  \"importer\": {\"id\": \"" << importer_for(*encoding)
           << "\", \"settings_version\": 1},\n  \"settings\": {},\n  \"sub_assets\": []\n}\n";
    stream.close();
    if (!stream)
      return false;
    // 同一文件系统内发布已关闭的完整文件；并行登记者只能有一方创建目标。
    fs::create_hard_link(staged, target, ec);
    return !ec;
  }();
  const auto reason = ec ? ec.message() : "临时文件写入失败";
  fs::remove(staged, ec);
  fs::remove(staging, ec);
  if (!published)
    return "Sidecar 写入或发布失败：" + path_text(target) + " (" + reason + ")";
  return id;
}

result<guid, std::string> read_asset_identity(const fs::path& source) {
  const auto encoding = encoding_for(source);
  if (!encoding)
    return std::string{"不支持的作者文件"};
  return read_identity(source, *encoding);
}
result<asset_source_map, std::string> scan_asset_sources(const fs::path& root,
                                                         source_selection selection) {
  asset_source_map output;
  std::vector<fs::path> sources;
  std::error_code ec;
  for (fs::recursive_directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
    if (selection == source_selection::registered &&
        it->path() == root / asset::project_loose_directory) {
      it.disable_recursion_pending();
      continue;
    }
    const auto status = it->symlink_status(ec);
    if (ec)
      break;
    if (!fs::is_regular_file(status))
      continue;
    auto path = it->path();
    if (encoding_for(path)) {
      if (selection == source_selection::registered && !fs::exists(sidecar_path(path), ec)) {
        if (ec)
          break;
        continue;
      }
      sources.push_back(std::move(path));
    } else if (path.extension() == ".meta") {
      path.replace_extension();
      if (!encoding_for(path))
        return "Sidecar 对应未知源类型：" + path_text(path);
      if (!fs::is_regular_file(fs::symlink_status(path, ec)))
        return "Sidecar 缺少对应源文件：" + path_text(path);
    }
  }
  if (ec)
    return "扫描资产目录失败：" + path_text(root) + " (" + ec.message() + ")";
  std::ranges::sort(sources);
  for (const auto& source : sources) {
    const auto encoding = *encoding_for(source);
    auto identity = read_identity(source, encoding);
    if (!identity)
      return path_text(source) + "：" + identity.error();
    const auto id = *identity;
    const auto relative = source.lexically_relative(root);
    const auto [existing, inserted] = output.emplace(id, asset_source{relative, encoding});
    if (!inserted)
      return "重复资产 GUID " + id.string() + "：" + path_text(existing->second.path) + "、" +
             path_text(relative);
  }
  return output;
}
} // namespace gneiss::tooling
