// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include "identity.h"
#include "writer.h"
namespace gneiss::asset::tools {
template <class T> struct imported {
  T descriptor{};
  std::vector<logical_chunk> chunks{};
};
struct media_outputs {
  identities metadata;
  caors::sha256_digest source_digest, metadata_digest;
  std::map<caors::guid, imported<mesh>> meshes;
  // 从源网格保留图元数，用于打包前核对场景覆盖。
  std::map<caors::guid, std::size_t> material_slots;
  std::map<caors::guid, imported<texture>> images;
  std::map<caors::guid, material> materials;
  std::map<caors::guid, std::string> prefabs;
  std::size_t bytes{};
};
// 可选 detail 在调用开始时清空，槽身份冲突时提供定位信息。
// 只生成候选映射。调用者显式决定是否提交，常规打包要求候选与已有映射相同。
outcome<std::shared_ptr<const media_outputs>>
import_glb(const std::string& data, const identities& previous,
           std::optional<std::string_view> confirmation = {}, caors::guid pbr_template = {},
           std::string* detail = nullptr);
// 输出绑定到当前文件和旧映射的确认模板，不修改源文件。
outcome<std::string> inspect_glb(const std::string& data, const identities& previous,
                                 caors::guid pbr_template = {}, std::string* detail = nullptr);
outcome<imported<audio_clip>> import_wav(std::string_view data);
outcome<imported<mesh>> import_mesh(std::string_view data);
outcome<imported<mesh>> import_obj(std::string_view text);
// 导入器统一输出顶行在前的直通 RGBA8，后续构建阶段共享。
struct rgba_image {
  std::uint32_t width{}, height{};
  std::vector<std::byte> pixels;
};
outcome<rgba_image> decode_png(std::string_view data);
outcome<imported<texture>> import_texture(std::string_view text);
}
