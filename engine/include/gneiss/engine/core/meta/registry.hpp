// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include <gneiss/engine/core/meta/export.hpp>

#include <gneiss/engine/core/base/result.hpp>
#include <gneiss/engine/core/meta/registry_fwd.hpp>
#include <gneiss/engine/core/meta/type.hpp>

#include <memory>

namespace gneiss::meta {
class registry_builder;
namespace detail {
class registration_target;
GNEISS_META_API error register_native(registry_builder&, const type_ops&);
}
struct type_definition;
struct property_ops;
struct enum_definition;
/** 独占注册环境；调用方串行构建，成功冻结后将共享读句柄交给消费者。 */
class registry_builder {
  friend class detail::registration_target;
  friend error detail::register_native(registry_builder&, const type_ops&);
  friend GNEISS_META_API error register_type(registry_builder&, const type_definition&,
                                             std::span<const property_ops>);
  friend GNEISS_META_API error register_enum(registry_builder&, const enum_definition&);
  registry_ref state_;

public:
  GNEISS_META_API registry_builder();
  registry_builder(const registry_builder&) = delete;
  registry_builder& operator=(const registry_builder&) = delete;
  registry_builder(registry_builder&&) noexcept = default;
  registry_builder& operator=(registry_builder&&) noexcept = default;
  [[nodiscard]] bool valid() const noexcept { return static_cast<bool>(state_); }
  [[nodiscard]] explicit operator bool() const noexcept { return valid(); }
  /** 查询已正式提交的类型或枚举；已消费的环境返回 false。 */
  [[nodiscard]] GNEISS_META_API bool contains(gneiss::type_id) const;
  [[nodiscard]] GNEISS_META_API bool contains(gneiss::guid) const;
  template <class T> [[nodiscard]] bool contains() const {
    return contains(runtime_type_of<std::remove_cvref_t<T>>());
  }
  /** 成功后消费写权限；失败时保留注册内容，允许补充声明再试。 */
  [[nodiscard]] GNEISS_META_API result<registry_ref> freeze() &;
};

/** 创建独立注册表并返回共享所有者；分配异常传播到异常边界。 */
[[nodiscard]] GNEISS_META_API registry_ref create_registry();
/** 进程共享的默认注册表；仅创建，不自动注册或冻结，由引擎模块持有至退出。 */
[[nodiscard]] GNEISS_META_API registry_ref default_registry();
[[nodiscard]] GNEISS_META_API error freeze(const registry_ref& state);
/** 查询冻结状态；注册表必须有效，空表属于契约错误。 */
[[nodiscard]] GNEISS_META_API bool is_frozen(const registry_ref& state);
/** 冻结注册对象的只读范围；保活注册表，不复制类型列表，包含已登记枚举。 */
class type_range {
  friend GNEISS_META_API type_range registered_types(const registry_ref&) noexcept;
  registry_ref registry_;
  const std::unique_ptr<detail::type_record>* records_{};
  std::size_t size_{};
  type_range(registry_ref registry, const std::unique_ptr<detail::type_record>* records,
             std::size_t size)
      : registry_(std::move(registry)), records_(records), size_(size) {}

public:
  type_range() = default;
  type_range(const type_range&) = default;
  type_range& operator=(const type_range&) = default;
  class iterator {
    friend class type_range;
    registry_ref registry_;
    const std::unique_ptr<detail::type_record>* records_{};
    std::size_t index_{};
    iterator(registry_ref registry, const std::unique_ptr<detail::type_record>* records,
             std::size_t index)
        : registry_(std::move(registry)), records_(records), index_(index) {}

  public:
    using value_type = meta::type;
    using difference_type = std::ptrdiff_t;
    using iterator_category = std::forward_iterator_tag;
    iterator() = default;
    iterator(const iterator&) = default;
    iterator& operator=(const iterator&) = default;
    [[nodiscard]] GNEISS_META_API meta::type operator*() const noexcept;
    using arrow_proxy = detail::range_arrow_proxy<meta::type>;
    [[nodiscard]] arrow_proxy operator->() const noexcept { return {**this}; }
    iterator& operator++() noexcept {
      ++index_;
      return *this;
    }
    iterator operator++(int) noexcept {
      auto old = *this;
      ++*this;
      return old;
    }
    friend bool operator==(const iterator&, const iterator&) = default;
  };
  [[nodiscard]] iterator begin() const noexcept { return {registry_, records_, 0}; }
  [[nodiscard]] iterator end() const noexcept { return {registry_, records_, size_}; }
  [[nodiscard]] std::size_t size() const noexcept { return size_; }
  [[nodiscard]] bool empty() const noexcept { return size_ == 0; }
  /** 下标必须小于 size()；越界属于调用契约错误。 */
  [[nodiscard]] GNEISS_META_API meta::type operator[](std::size_t) const noexcept;
};
/** 借用全部正式记录，遍历顺序未指定；空句柄或尚未发布时返回空范围。 */
[[nodiscard]] GNEISS_META_API type_range registered_types(const registry_ref&) noexcept;
[[nodiscard]] inline error freeze() { return freeze(default_registry()); }
[[nodiscard]] inline bool is_frozen() { return is_frozen(default_registry()); }
[[nodiscard]] inline type_range registered_types() {
  return registered_types(default_registry());
}

} // namespace gneiss::meta

template <> inline constexpr bool std::ranges::enable_borrowed_range<gneiss::meta::type_range> = true;
