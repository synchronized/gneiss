// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include <caors/base/sha256.h>
#include <caors/meta/cap/facade_base.h>
#include <caors/serialization/plan_set.h>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace gneiss {
struct reflection_generation;
namespace asset {
enum class encoding { json, messagepack };
enum class semantic : std::uint32_t { record = 1, positions, indices, rgba8, pcm_s16 };
struct stream_part {
  std::uint32_t id;
  semantic usage;
  std::uint32_t codec;
  std::size_t offset, stored, decoded;
  caors::sha256_digest digest;
  // 发布前由类型加载器补充，数据线程只借用独立的值。
  std::uint32_t bound{};
  bool (*validate)(std::span<const std::byte>, std::uint32_t){};
};
// 使用同代反射计划解码固定大小的数据值，依赖准备由 Manager 负责。
class loader_ops {
public:
  using payload = std::shared_ptr<const void>;
  using build_fn = payload (*)(const reflection_generation&, std::span<const std::byte>, encoding);
  loader_ops() = default;
  template <class T, auto Decode> static loader_ops reflected() {
    loader_ops ops;
    ops.type_ = caors::type_id_of<T>();
    ops.bytes_ = sizeof(T);
    ops.build_ = [](const reflection_generation& generation, std::span<const std::byte> bytes,
                    encoding format) -> payload {
      std::optional<T> value = Decode(generation, bytes, format);
      if (!value)
        return {};
      return std::make_shared<const T>(std::move(*value));
    };
    return ops;
  }
  // 可变长文档按解压后的输入字节数追加驻留额度，避免只计图容器本身。
  template <class T, auto Decode> static loader_ops document() {
    auto ops = reflected<T, Decode>();
    ops.document_ = true;
    return ops;
  }
  [[nodiscard]] bool is_document() const { return document_; }
  using layout_fn = bool (*)(const void*, std::span<stream_part>);
  template <class T, auto Decode, auto Layout> static loader_ops streamed() {
    auto ops = reflected<T, Decode>();
    ops.layout_ = [](const void* value, std::span<stream_part> parts) {
      return Layout(*static_cast<const T*>(value), parts);
    };
    return ops;
  }
  [[nodiscard]] auto layout() const { return layout_; }
  [[nodiscard]] auto type() const { return type_; }
  [[nodiscard]] auto size() const { return bytes_; }
  [[nodiscard]] auto build() const { return build_; }

private:
  caors::type_id type_{};
  std::size_t bytes_{};
  build_fn build_{};
  layout_fn layout_{};
  bool document_{};
};
class loader_view;
struct loader {
  using ops_type = loader_ops;
  using facade_type = loader_view;
  static bool validate(const caors::meta::cap::binding<loader>& binding) {
    return binding.ops.build() != nullptr;
  }
};
class loader_view final : public caors::meta::cap::facade_base<loader> {
  friend class caors::meta::type;
  using facade_base::facade_base;

public:
  [[nodiscard]] loader_ops operations() const { return valid() ? binding_->ops : loader_ops{}; }
};

// 仅从同一注册代的类型与计划派生，不持有项目或运行时服务。
class catalog {
public:
  struct descriptor {
    caors::stable_type_id stable;
    loader_ops ops;
  };
  static std::optional<catalog> build(const caors::meta::registry_ref& registry,
                                      const caors::serialization::plan_set_ref& plans,
                                      std::span<const caors::stable_type_id> roots) {
    catalog result;
    for (auto id : roots) {
      auto type = registry.resolve(id);
      if (!id || !type || !plans.find(type) || result.find(id))
        return {};
      auto ops = type.capability<loader>().operations();
      if (!ops.build() || ops.type() != type.id() || result.find(type.id()))
        return {};
      result.entries_.push_back({id, ops});
    }
    return result;
  }
  [[nodiscard]] const descriptor* find(caors::stable_type_id id) const {
    for (auto& item : entries_)
      if (item.stable == id)
        return &item;
    return nullptr;
  }
  [[nodiscard]] const descriptor* find(caors::type_id id) const {
    for (auto& item : entries_)
      if (item.ops.type() == id)
        return &item;
    return nullptr;
  }

private:
  std::vector<descriptor> entries_;
};
}
} // namespace gneiss
