// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include <gneiss/engine/core/data/property_id.hpp>
#include <gneiss/engine/core/meta/access_mode.hpp>
#include <gneiss/engine/core/meta/export.hpp>

#include <gneiss/engine/core/base/error.hpp>
#include <gneiss/engine/core/base/guid.hpp>
#include <gneiss/engine/core/base/ref.hpp>
#include <gneiss/engine/core/base/result.hpp>
#include <gneiss/engine/core/base/type_id.hpp>
#include <gneiss/engine/core/data/value.hpp>
#include <gneiss/engine/core/meta/metadata.hpp>
#include <gneiss/engine/core/meta/registry_fwd.hpp>
#include <gneiss/engine/core/meta/type_types.hpp>

#include <concepts>
#include <cstdint>
#include <iterator>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace gneiss::meta {
namespace cap {
struct object_metadata_ops;
template <access_mode> class basic_object_view;
}
struct type_ops;
namespace detail {
struct property_record;
/** 迭代器按值返回句柄；箭头访问的地址只在代理存活期间有效。 */
template <class T> struct range_arrow_proxy {
  T value;
  const T* operator->() const noexcept { return &value; }
};
}
/** 注册时约束内存读写；消费侧查询实际 capabilities。 */
enum class property_access : std::uint8_t { read_write, read_only };
// NOLINTNEXTLINE(performance-enum-size): 保留完整 ABI 标志位。
/** 属性读取与直接借用策略。可写借用可显式绕过访问器 setter。 */
enum class property_borrow : std::uint8_t { automatic, copy, const_borrow, mutable_borrow };
enum class property_capabilities : std::uint32_t { none = 0, readable = 1, writable = 2 };
template <typename T>
concept property_flag_type = std::same_as<T, property_capabilities>;
template <property_flag_type T> [[nodiscard]] constexpr T operator|(T left, T right) noexcept {
  return static_cast<T>(static_cast<std::uint32_t>(left) | static_cast<std::uint32_t>(right));
}
template <property_flag_type T> [[nodiscard]] constexpr T operator&(T left, T right) noexcept {
  return static_cast<T>(static_cast<std::uint32_t>(left) & static_cast<std::uint32_t>(right));
}
template <property_flag_type T> constexpr T& operator|=(T& left, T right) noexcept {
  return left = left | right;
}
template <property_flag_type T> constexpr T& operator&=(T& left, T right) noexcept {
  return left = left & right;
}
template <property_flag_type T> [[nodiscard]] constexpr bool has_flags(T value, T flags) noexcept {
  return (value & flags) == flags;
}
struct property_ops;
} // namespace gneiss::meta

namespace gneiss::meta {
class type;
template <access_mode Access> class basic_instance;
using const_instance = basic_instance<access_mode::read_only>;
using instance = basic_instance<access_mode::read_write>;
template <access_mode Access> class basic_value_ref;
using const_value_ref = basic_value_ref<access_mode::read_only>;
using value_ref = basic_value_ref<access_mode::read_write>;
class any;
class property_range;
/** 冻结属性句柄；保活注册表，不持有被访问对象。 */
class property final {
public:
  property() = default;
  property(const property&) = default;
  property& operator=(const property&) = default;
  /** 是否指向已发布的属性记录；不表示目标对象仍然存活。 */
  [[nodiscard]] explicit operator bool() const noexcept { return record_ != nullptr; }
  /** 借用冻结扩展元数据；缺少此类扩展返回 nullptr，寿命受句柄保护。 */
  template <class T> [[nodiscard]] const T* extension() const noexcept {
    return static_cast<const T*>(extension(runtime_type_of<T>()));
  }
  [[nodiscard]] GNEISS_META_API const void* extension(gneiss::type_id) const noexcept;
  [[nodiscard]] GNEISS_META_API property_id id() const noexcept;
  [[nodiscard]] GNEISS_META_API std::string_view name() const noexcept;
  /** 最初声明该属性的类型，保留所属注册表；空属性返回空类型。 */
  [[nodiscard]] GNEISS_META_API meta::type declaring_type() const noexcept;
  [[nodiscard]] GNEISS_META_API meta::type type() const;
  [[nodiscard]] GNEISS_META_API property_capabilities capabilities() const noexcept;
  [[nodiscard]] bool readable() const noexcept {
    return has_flags(capabilities(), property_capabilities::readable);
  }
  [[nodiscard]] bool writable() const noexcept {
    return has_flags(capabilities(), property_capabilities::writable);
  }
  template <access_mode Access> [[nodiscard]] bool borrowable() const noexcept {
    return supports_borrow(Access);
  }
  [[nodiscard]] bool const_borrowable() const noexcept {
    return supports_borrow(access_mode::read_only);
  }
  [[nodiscard]] GNEISS_META_API result<any> get(const const_instance&) const;
  [[nodiscard]] GNEISS_META_API result<any> copy(const const_instance&) const;
  [[nodiscard]] GNEISS_META_API error set(const instance&, const const_instance&) const;
  template <access_mode Access>
  [[nodiscard]] GNEISS_META_API basic_instance<Access>
  try_borrow(const basic_instance<Access>&) const;
  [[nodiscard]] GNEISS_META_API const_instance try_borrow_const(const const_instance&) const;
  /** 绑定宿主上的逻辑位置。宿主必须属于同一注册表，继承字段按原规则调整地址。 */
  [[nodiscard]] GNEISS_META_API result<const_value_ref> bind(const const_instance&) const;
  [[nodiscard]] GNEISS_META_API result<value_ref> bind(const instance&) const;

private:
  template <access_mode Access>
  [[nodiscard]] result<basic_value_ref<Access>> bind_to(const basic_instance<Access>&) const;

  friend class property_range;
  friend struct cap::object_metadata_ops;
  template <access_mode> friend class cap::basic_object_view;
  [[nodiscard]] GNEISS_META_API bool supports_borrow(access_mode) const noexcept;
  [[nodiscard]] GNEISS_META_API const property_ops* binding() const noexcept;
  property(registry_ref registry, const detail::property_record* record)
      : registry_(std::move(registry)), record_(record) {}
  registry_ref registry_;
  const detail::property_record* record_{};
};
/** 借用冻结字段指针索引并保活注册表；遍历不分配、不复制属性列表。 */
class property_range final {
public:
  class iterator {
  public:
    using value_type = property;
    using difference_type = std::ptrdiff_t;
    using iterator_category = std::forward_iterator_tag;
    iterator() = default;
    iterator(const iterator&) = default;
    iterator& operator=(const iterator&) = default;
    [[nodiscard]] GNEISS_META_API property operator*() const noexcept;
    using arrow_proxy = detail::range_arrow_proxy<property>;
    [[nodiscard]] arrow_proxy operator->() const noexcept { return {**this}; }
    iterator& operator++() noexcept {
      ++index_;
      return *this;
    }
    iterator operator++(int) noexcept {
      auto previous = *this;
      ++*this;
      return previous;
    }
    friend bool operator==(const iterator&, const iterator&) = default;

  private:
    friend class property_range;
    iterator(registry_ref registry, const detail::property_record* const* records,
             std::size_t index)
        : registry_(std::move(registry)), records_(records), index_(index) {}
    registry_ref registry_;
    const detail::property_record* const* records_{};
    std::size_t index_{};
  };
  property_range() = default;
  property_range(const property_range&) = default;
  property_range& operator=(const property_range&) = default;
  [[nodiscard]] iterator begin() const noexcept { return {registry_, records_, 0}; }
  [[nodiscard]] iterator end() const noexcept { return {registry_, records_, size_}; }
  [[nodiscard]] GNEISS_META_API property operator[](std::size_t index) const noexcept;
  [[nodiscard]] std::size_t size() const noexcept { return size_; }
  [[nodiscard]] bool empty() const noexcept { return size_ == 0; }

private:
  friend class type_registry_state;
  friend struct cap::object_metadata_ops;
  property_range(registry_ref registry, const detail::property_record* const* records,
                 std::size_t size)
      : registry_(std::move(registry)), records_(records), size_(size) {}
  registry_ref registry_;
  const detail::property_record* const* records_{};
  std::size_t size_{};
};
}

template <> inline constexpr bool std::ranges::enable_borrowed_range<gneiss::meta::property_range> = true;
