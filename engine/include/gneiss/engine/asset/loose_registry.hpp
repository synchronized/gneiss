// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors
#pragma once

#include <gneiss/engine/core/base/guid.hpp>
#include <gneiss/engine/core/base/result.hpp>
#include <gneiss/engine/core/base/sha256.hpp>
#include <gneiss/engine/export.hpp>
#include <string>
#include <string_view>
#include <vector>

namespace gneiss::asset {
/** Editor 开发构建位于工程的 asset:// 挂载下。 */
inline constexpr std::string_view project_loose_directory = ".gneiss-loose";
/** 单个不可变文件；相对定位符由完整内容摘要导出。 */
struct loose_object {
  std::uint64_t size{};
  sha256_digest digest{};
  [[nodiscard]] GNEISS_ENGINE_API std::string path() const;
};
enum class loose_encoding : std::uint32_t { material_json = 1, png, ktx2 };
struct loose_entry {
  guid id;
  guid type;
  std::uint32_t schema{1};
  loose_encoding encoding{};
  loose_object payload;
  /** 解码前必须就绪的资产，按 GUID 升序去重。 */
  std::vector<guid> required{};
};

/** 编码与解码均要求资产 ID 非空且严格升序，返回的缓冲或记录独立拥有数据。 */
[[nodiscard]] GNEISS_ENGINE_API result<std::vector<std::byte>>
encode_loose_registry(std::span<const loose_entry> entries);
[[nodiscard]] GNEISS_ENGINE_API result<std::vector<loose_entry>>
decode_loose_registry(std::span<const std::byte> bytes);
[[nodiscard]] GNEISS_ENGINE_API std::string encode_loose_manifest(const loose_object& registry);
[[nodiscard]] GNEISS_ENGINE_API result<loose_object>
decode_loose_manifest(std::span<const std::byte> bytes);
} // namespace gneiss::asset
