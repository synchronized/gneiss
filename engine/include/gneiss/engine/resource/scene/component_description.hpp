// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors
#pragma once
#include <gneiss/engine/resource/export.hpp>
#include <gneiss/engine/core/meta/cap/sequence/model.hpp>
#include <gneiss/engine/core/meta/instance.hpp>
#include <gneiss/engine/core/meta/object.hpp>
#include <gneiss/engine/core/serialization/json.hpp>
#include <gneiss/engine/core/serialization/value.hpp>
#include <gneiss/engine/core/traits/type_identity.hpp>
#include <algorithm>
#include <functional>
#include <initializer_list>
#include <stdexcept>
#include <type_traits>
#include <utility>
namespace gneiss {
/** 不可变组件描述的多态基类；编辑时复制具体类型并替换引用。 */
class component_description_base : public meta::object {
public:
  static constexpr std::string_view type_name = "component_description_base";
  static constexpr gneiss::guid type_guid =
      gneiss::guid::literal("8bbd9682-e941-46a2-936a-b4ad959b2546");
  /** 组件实例身份；新建生成，编辑与文件恢复保持。 */
  gneiss::guid uuid = gneiss::guid::generate();
  [[nodiscard]] gneiss::guid guid(const meta::registry_ref& registry) const {
    return dynamic_type(registry).guid();
  }
  [[nodiscard]] gneiss::guid guid() const { return dynamic_type().guid(); }
  template <class T> const T* get() const {
    return dynamic_type({}).id() == runtime_type_of<T>() ? static_cast<const T*>(dynamic_address())
                                                         : nullptr;
  }
  result<meta::const_instance> view(const meta::registry_ref& registry) const {
    return meta::const_instance::from_object(dynamic_type(registry), dynamic_address());
  }
  result<meta::const_instance> view() const {
    return meta::const_instance::from_object(dynamic_type(), dynamic_address());
  }
};
using component_description = ref<const component_description_base>;
/** 提交组件编辑前执行领域规则；结构编解码本身不承担这些规则。 */
GNEISS_RESOURCE_API serialization::diagnostic validate_component_description(const component_description&);
GNEISS_RESOURCE_API serialization::diagnostic
validate_component_description(const meta::registry_ref& registry, const component_description&);
template <class T>
  requires std::derived_from<T, component_description_base>
component_description make_component_description(T value) {
  return make_ref<const T>(std::move(value));
}
/** 在独立对象上指定身份，不修改调用方持有的不可变描述。 */
inline result<component_description> with_component_identity(const meta::registry_ref& registry,
                                                             const component_description& source,
                                                             guid identity) {
  if (!source || !identity)
    return error::invalid_argument;
  if (source->uuid == identity)
    return source;
  auto encoded = serialization::json::encode_bytes(serialization::write_context{registry}, source);
  if (!encoded)
    return encoded.error().error;
  auto copied = serialization::json::decode<ref<component_description_base>>(
      serialization::read_context{registry}, *encoded);
  if (!copied)
    return copied.error().error;
  if (!*copied)
    return error::invalid_argument;
  (*copied)->uuid = identity;
  return component_description{std::move(*copied)};
}
inline result<component_description> with_component_identity(const component_description& source,
                                                             guid identity) {
  if (!source || !identity)
    return error::invalid_argument;
  if (source->uuid == identity)
    return source;
  return with_component_identity(source->dynamic_type().registry(), source, identity);
}
/** 每个描述类型至多一项；替换保留实例身份，删除后新增生成新身份。 */
class component_descriptions final {
public:
  component_descriptions() = default;
  component_descriptions(std::initializer_list<component_description> values) {
    for (const auto& value : values) {
      if (!value || std::ranges::find(values_, native_type(value), native_type) != values_.end())
        throw std::invalid_argument("重复组件描述类型");
      set(value);
    }
  }
  [[nodiscard]] const component_description* find(const meta::registry_ref& registry,
                                                  guid type) const {
    auto found = std::ranges::find(values_, type, [&](const auto& v) { return v->guid(registry); });
    return found == values_.end() ? nullptr : &*found;
  }
  [[nodiscard]] const component_description* find(guid type) const {
    auto found = std::ranges::find(values_, type, [](const auto& v) { return v->guid(); });
    return found == values_.end() ? nullptr : &*found;
  }
  [[nodiscard]] guid identity(const meta::registry_ref& registry, guid type) const {
    const auto* value = find(registry, type);
    return value ? (*value)->uuid : guid{};
  }
  [[nodiscard]] guid identity(guid type) const {
    auto found = std::ranges::find(values_, type, [](const auto& v) { return v->guid(); });
    return found == values_.end() ? guid{} : (*found)->uuid;
  }
  [[nodiscard]] const component_description* find_instance(guid uuid) const noexcept {
    auto found = std::ranges::find(values_, uuid, [](const auto& value) { return value->uuid; });
    return found == values_.end() ? nullptr : &*found;
  }
  template <class T> [[nodiscard]] const T* get() const {
    for (const auto& value : values_)
      if (const auto* typed = value->template get<T>())
        return typed;
    return nullptr;
  }
  template <class T>
    requires std::derived_from<T, component_description_base>
  void set(T value) {
    if (const auto* existing = get<T>())
      value.uuid = existing->uuid;
    set(make_component_description(std::move(value)));
  }
  void set(component_description value) { set_impl(nullptr, std::move(value)); }
  void set(const meta::registry_ref& registry, component_description value) {
    set_impl(&registry, std::move(value));
  }

private:
  void set_impl(const meta::registry_ref* registry, component_description value) {
    if (!value)
      throw std::invalid_argument("组件描述不能为空");
    const auto type = native_type(value);
    auto found = std::ranges::find(values_, type, native_type);
    auto identity = found == values_.end() ? value->uuid : (*found)->uuid;
    if (!identity)
      identity = guid::generate();
    auto accepted = registry ? with_component_identity(*registry, value, identity)
                             : with_component_identity(value, identity);
    if (!accepted)
      throw std::runtime_error("无法复制组件描述身份");
    if (std::ranges::any_of(values_, [&](const auto& existing) {
          return native_type(existing) != type && existing->uuid == (*accepted)->uuid;
        }))
      throw std::invalid_argument("重复组件实例身份");
    if (found == values_.end())
      values_.push_back(std::move(*accepted));
    else
      *found = std::move(*accepted);
  }

public:
  /** 在独立候选上编辑并校验；失败不改变集合或原引用，不支持的捕获不回退到浅拷贝。 */
  template <class T, class F>
  [[nodiscard]] error update(const meta::registry_ref& registry, F&& edit) {
    const auto* source = get<T>();
    if (!source)
      return error::not_found;
    const auto identity = source->uuid;
    auto captured = serialization::capture_value(serialization::write_context{registry}, *source);
    if (!captured)
      return captured.error().error;
    auto candidate =
        serialization::restore_value<T>(serialization::read_context{registry}, *captured);
    if (!candidate)
      return candidate.error().error;
    if constexpr (std::is_void_v<std::invoke_result_t<F, T&>>) {
      std::invoke(std::forward<F>(edit), *candidate);
    } else {
      static_assert(std::same_as<std::invoke_result_t<F, T&>, error>);
      auto status = std::invoke(std::forward<F>(edit), *candidate);
      if (status.failed())
        return status;
    }
    // 回调可替换内嵌引用；提交前再冻结，校验新内容并隔离回调持有的别名。
    auto edited = serialization::capture_value(serialization::write_context{registry}, *candidate);
    if (!edited)
      return edited.error().error;
    auto accepted = serialization::restore_value<T>(serialization::read_context{registry}, *edited);
    if (!accepted)
      return accepted.error().error;
    auto committed = make_component_description(std::move(*accepted));
    auto validation = validate_component_description(registry, committed);
    if (validation.error.failed())
      return validation.error;
    auto identified = with_component_identity(registry, committed, identity);
    if (!identified)
      return identified.error();
    set(registry, std::move(*identified));
    return error::success;
  }
  void erase(const meta::registry_ref& registry, guid type) {
    std::erase_if(values_, [&](const auto& v) { return v->guid(registry) == type; });
  }
  void erase(guid type) {
    std::erase_if(values_, [type](const auto& v) { return v->guid() == type; });
  }
  template <class T> void erase() { erase(type_identity<T>::guid()); }
  /** 只读借用；替换、增删后须重新获取借用。 */
  const std::vector<component_description>& entries() const noexcept { return values_; }
  /** 文件与版本恢复使用显式身份；拒绝 nil、重复 UUID 和重复类型。 */
  error replace(const std::vector<component_description>& values) {
    for (std::size_t i = 0; i < values.size(); ++i) {
      if (!values[i] || !values[i]->uuid)
        return error::invalid_argument;
      for (std::size_t j = 0; j < i; ++j)
        if (values[j]->uuid == values[i]->uuid ||
            native_type(values[j]) == native_type(values[i]))
          return error::invalid_argument;
    }
    auto candidate = values;
    values_.swap(candidate);
    return error::success;
  }
  [[nodiscard]] bool empty() const noexcept { return values_.empty(); }
  [[nodiscard]] std::size_t size() const noexcept { return values_.size(); }
  auto begin() const noexcept { return values_.begin(); }
  auto end() const noexcept { return values_.end(); }

private:
  static type_id native_type(const component_description& value) {
    return value->dynamic_type({}).id();
  }
  std::vector<component_description> values_;
};
}
namespace gneiss::meta {
template <> struct cap::sequence_identity_traits<component_descriptions> {
  static constexpr bool enabled = true;
  static guid identity(const component_description& entry) noexcept {
    return entry ? entry->uuid : guid{};
  }
};
/** 只读序列访问；解码整组校验后替换，禁止绕过集合约束修改元素。 */
template <> struct cap::sequence_traits<component_descriptions> {
  using value_type = component_descriptions;
  static constexpr bool enabled = true;
  using element = component_description;
  static std::size_t size(const component_descriptions& value) { return value.size(); }
  static const element* at(const component_descriptions& value, std::size_t index) {
    return &value.entries()[index];
  }
  static error replace(component_descriptions& target, const std::vector<element>& values) {
    return target.replace(values);
  }
};
}
