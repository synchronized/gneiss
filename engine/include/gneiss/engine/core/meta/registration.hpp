// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors
#pragma once
#include <gneiss/engine/core/meta/export.hpp>

#include <gneiss/engine/core/meta/object_type.hpp>
#include <gneiss/engine/core/meta/ops/type_ops.hpp>
#include <gneiss/engine/core/meta/registry.hpp>
#include <gneiss/engine/core/meta/type_definition.hpp>
#include <gneiss/engine/core/traits/type_identity.hpp>

#include <functional>
#include <new>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace gneiss::meta {
/** 深拷贝枚举显示项；同一 C++ 类型只登记一次，冻结后禁止修改。 */
[[nodiscard]] GNEISS_META_API error register_enum(const registry_ref&, const enum_definition&);
/** 深拷贝元数据；重复 GUID 或非空运行期 ID 返回 invalid_argument，冻结后禁止注册。 */
[[nodiscard]] GNEISS_META_API error register_type(const registry_ref& state,
                                                  const type_definition& desc);
/** 同时登记全部字段绑定；bindings 与 properties 顺序对应，失败不登记类型。 */
[[nodiscard]] GNEISS_META_API error register_type(const registry_ref&, const type_definition&,
                                                  std::span<const property_ops>);
/** 在宿主构建环境中提交低层定义；纯动态类型可仅提供 GUID。 */
[[nodiscard]] GNEISS_META_API error register_type(registry_builder&, const type_definition&,
                                                  std::span<const property_ops> = {});
[[nodiscard]] GNEISS_META_API error register_enum(registry_builder&, const enum_definition&);
inline error register_enum(const enum_definition& definition) {
  return register_enum(default_registry(), definition);
}

/** 以下重载使用默认注册表；错误与显式 registry 接口一致，不隐式冻结。 */
[[nodiscard]] inline error register_type(const type_definition& desc) {
  return register_type(default_registry(), desc);
}
[[nodiscard]] inline error register_type(const type_definition& desc,
                                         std::span<const property_ops> bindings) {
  return register_type(default_registry(), desc, bindings);
}

namespace detail {
template <class T, class Definition> error complete_identity(Definition& definition) noexcept {
  using type = std::remove_cvref_t<T>;
  const auto guid = type_identity<type>::guid();
  const auto name = type_identity<type>::name();
  if ((guid && definition.guid && guid != definition.guid) ||
      (!name.empty() && !definition.name.empty() && name != definition.name))
    return error::invalid_argument;
  if (!definition.guid)
    definition.guid = guid;
  if (definition.name.empty())
    definition.name = name;
  const auto id = runtime_type_of<type>();
  if (!id || (definition.type_id && definition.type_id != id))
    return error::invalid_argument;
  definition.type_id = id;
  if constexpr (std::is_void_v<type>)
    return error::invalid_argument;
  else
    definition.native = &detail::ops_of<type>();
  return error::success;
}
}
/** 从规范化 C++ 类型提取身份；显式身份与 traits 冲突时拒绝注册。 */
template <class T>
[[nodiscard]] error register_type(const registry_ref& registry, type_definition definition,
                                  std::span<const property_ops> bindings = {}) {
  auto status = detail::complete_identity<T>(definition);
  return status.failed() ? status : register_type(registry, definition, bindings);
}

template <class T>
[[nodiscard]] error register_type(type_definition definition,
                                  std::span<const property_ops> bindings = {}) {
  return register_type<T>(default_registry(), definition, bindings);
}
namespace detail {
GNEISS_META_API error register_native(const registry_ref&, const type_ops&);
/** 迁移期间旧显式入口保持共享所有权；宿主构建入口只弱关联写入目标。 */
class registration_target {
  template <class E>
    requires std::is_enum_v<E>
  friend class enum_builder;
  template <class T> friend class type_builder;
  template <class T> friend class capability_builder;
  std::variant<registry_ref, std::weak_ptr<type_registry_state>> state_;
  explicit registration_target(registry_ref state) noexcept : state_(std::move(state)) {}
  explicit registration_target(registry_builder& builder) noexcept
      : state_(std::weak_ptr{builder.state_}) {}
  [[nodiscard]] result<registry_ref> acquire() const {
    if (const auto* legacy = std::get_if<registry_ref>(&state_))
      return *legacy;
    auto state = std::get<std::weak_ptr<type_registry_state>>(state_).lock();
    if (!state || is_frozen(state))
      return error::invalid_state;
    return state;
  }
};
/** C++ 枚举的类型安全注册；保存类型身份、扩展及显示项，不自动约束枚举业务值域。 */
template <class E>
  requires std::is_enum_v<E>
class enum_builder {
public:
  enum_builder() : registry_(default_registry()) {}
  explicit enum_builder(registry_builder& builder) noexcept : registry_(builder) {}
  explicit enum_builder(registry_ref registry) noexcept : registry_(std::move(registry)) {}
  /** 显式补充身份；与已有 traits 冲突时由 commit 拒绝。名称在注册期间自有。 */
  enum_builder& name(std::string_view name) {
    if (committed_ || status_.failed())
      return *this;
    name_ = name;
    return *this;
  }
  enum_builder& guid(gneiss::guid guid) noexcept {
    if (!committed_ && !status_.failed())
      guid_ = guid;
    return *this;
  }
  /** 类型扩展由消费模块解释，注册器仅按类型保存不可变副本。 */
  template <class Extension> enum_builder& metadata(Extension value) {
    if (!committed_ && status_.ok())
      status_ = extensions_.insert(std::move(value));
    return *this;
  }
  enum_builder& schema_version(std::uint32_t version) noexcept {
    if (committed_ || status_.failed())
      return *this;
    version_ = version;
    return *this;
  }
  /** 按注册对象类型生成扩展；生成错误记录到 commit，不引入消费模块依赖。 */
  template <class Factory> enum_builder& extend(Factory factory) {
    if (committed_ || status_.failed())
      return *this;
    auto extension = factory.template operator()<E>();
    if (!extension)
      status_ = extension.error();
    else
      status_ = extensions_.insert(std::move(*extension));
    return *this;
  }
  enum_builder& value(std::string_view name, E input) {
    if (committed_ || status_.failed())
      return *this;
    entries_.push_back({std::string(name), detail::scalar_value(input)});
    return *this;
  }
  error commit() {
    if (committed_)
      return error::invalid_state;
    auto registry = registry_.acquire();
    if (!registry)
      return registry.error();
    if (status_.failed())
      return status_;
    std::vector<enum_entry> entries;
    entries.reserve(entries_.size());
    for (const auto& entry : entries_)
      entries.push_back({entry.name, entry.data});
    enum_definition definition{.guid = guid_,
                               .schema_version = version_,
                               .name = name_,
                               .kind = detail::reflected_value_kind<E>(),
                               .entries = entries,
                               .extensions = extensions_};
    auto status = detail::complete_identity<E>(definition);
    if (status.ok())
      status = register_enum(*registry, definition);
    committed_ = status.ok();
    return status;
  }

private:
  registration_target registry_;
  struct entry {
    std::string name;
    gneiss::value data;
  };
  std::vector<entry> entries_;
  std::string name_;
  gneiss::guid guid_{};
  std::uint32_t version_ = 1;
  meta::metadata extensions_{};
  error status_ = error::success;
  bool committed_ = false;
};
/** 注册期间拥有字段名称；不持有实例。需外部同步，commit 成功后不可复用。
 * 访问器只在调用期间借用对象，setter 须先校验再修改，失败保持原对象。
 * 预期错误返回结果码，分配或用户扩展异常向调用方传播。 */
template <class T> class capability_builder;
template <class T> class type_builder {
  friend class capability_builder<T>;
  using object_type = std::remove_cvref_t<T>;
  struct entry {
    property_id id;
    std::string name;
    gneiss::guid guid;
    property_access access;
    property_ops binding;
    meta::metadata extensions{};
  };

public:
  /** 借用注册器及稳定字段索引；注册器移动/销毁后失效，不隐式提交。
   * operator() 仅附加当前字段扩展，metadata/extend 仍作用于类型。 */
  class property_builder {
  public:
    template <class... Extensions> property_builder& operator()(Extensions... values) {
      (owner_->add_extension(index_, std::move(values)), ...);
      return *this;
    }
    template <auto... Accessors>
    property_builder property(property_id id, std::string_view name,
                              property_access access = property_access::read_write,
                              property_borrow borrow = property_borrow::automatic) {
      return owner_->template property<Accessors...>(id, name, access, borrow);
    }
    template <auto Getter>
    property_builder readonly(property_id id, std::string_view name,
                              property_borrow borrow = property_borrow::automatic) {
      return owner_->template readonly<Getter>(id, name, borrow);
    }
    template <class Value, auto Setter>
    property_builder writeonly(property_id id, std::string_view name) {
      return owner_->template writeonly<Value, Setter>(id, name);
    }
    template <class Base> type_builder& base() { return owner_->template base<Base>(); }
    template <class Extension> type_builder& metadata(Extension value) {
      return owner_->metadata(std::move(value));
    }
    template <class Factory> type_builder& extend(Factory factory) {
      return owner_->extend(std::move(factory));
    }
    type_builder& name(std::string_view name) { return owner_->name(name); }
    type_builder& guid(gneiss::guid guid) noexcept { return owner_->guid(guid); }
    type_builder& schema_version(std::uint32_t version) noexcept {
      return owner_->schema_version(version);
    }
    [[nodiscard]] error commit() { return owner_->commit(); }

  private:
    friend class type_builder;
    property_builder(type_builder& owner, std::size_t index) : owner_(&owner), index_(index) {}
    type_builder* owner_;
    std::size_t index_;
  };
  type_builder() : registry_(default_registry()) {}
  explicit type_builder(registry_builder& builder) noexcept : registry_(builder) {}
  explicit type_builder(registry_ref registry) noexcept : registry_(std::move(registry)) {}
  /** 显式补充身份；与已有 traits 冲突时由 commit 拒绝。名称在注册期间自有。 */
  type_builder& name(std::string_view name) {
    if (committed_ || status_.failed())
      return *this;
    name_ = name;
    return *this;
  }
  type_builder& guid(gneiss::guid guid) noexcept {
    if (!committed_ && !status_.failed())
      guid_ = guid;
    return *this;
  }
  /** 类型扩展由消费模块解释，注册器仅按类型保存不可变副本。 */
  template <class Extension> type_builder& metadata(Extension value) {
    if (!committed_ && status_.ok())
      status_ = extensions_.insert(std::move(value));
    return *this;
  }
  type_builder& schema_version(std::uint32_t version) noexcept {
    if (committed_ || status_.failed())
      return *this;
    version_ = version;
    return *this;
  }
  template <auto Member>
  property_builder property(property_id id, std::string_view name,
                            property_access access = property_access::read_write,
                            property_borrow borrow = property_borrow::automatic) {
    static_assert(std::is_member_object_pointer_v<decltype(Member)>);
    using returned = std::invoke_result_t<decltype(Member), object_type&>;
    using property_type = std::remove_cvref_t<returned>;
    auto ops = getter_ops<Member>();
    if constexpr (!std::is_const_v<std::remove_reference_t<returned>>)
      ops.borrow = [](void* owner) -> void* {
        return std::addressof(std::invoke(Member, *static_cast<object_type*>(owner)));
      };
    if (access == property_access::read_write &&
        (borrow == property_borrow::copy || borrow == property_borrow::const_borrow)) {
      if constexpr (std::is_assignable_v<returned, const property_type&>)
        ops.write = [](void* owner, const void* value) {
          std::invoke(Member, *static_cast<object_type*>(owner)) =
              *static_cast<const property_type*>(value);
          return error::success;
        };
    }
    return add<property_type>(id, name, access, ops, borrow);
  }
  template <auto Getter, auto Setter>
  property_builder property(property_id id, std::string_view name,
                            property_access access = property_access::read_write,
                            property_borrow borrow = property_borrow::automatic) {
    using returned = std::invoke_result_t<decltype(Getter), const object_type&>;
    using property_type = std::remove_cvref_t<returned>;
    auto ops = getter_ops<Getter>();
    ops.write = &write_property<property_type, Setter>;
    if constexpr (std::is_same_v<returned, property_type&>)
      if (borrow == property_borrow::mutable_borrow)
        ops.borrow = [](void* owner) -> void* {
          return std::addressof(std::invoke(Getter, *static_cast<const object_type*>(owner)));
        };
    return add<property_type>(id, name, access, ops, borrow);
  }
  template <class Value, auto Setter>
  property_builder writeonly(property_id id, std::string_view name) {
    property_ops ops;
    ops.write = &write_property<Value, Setter>;
    return add<Value>(id, name, property_access::read_write, ops);
  }
  template <auto Getter>
  property_builder readonly(property_id id, std::string_view name,
                            property_borrow borrow = property_borrow::automatic) {
    using property_type =
        std::remove_cvref_t<std::invoke_result_t<decltype(Getter), const object_type&>>;
    return add<property_type>(id, name, property_access::read_only, getter_ops<Getter>(), borrow);
  }
  /** 注册唯一直接基类；继承属性参与遍历，冻结时拒绝属性 ID 或名称冲突。 */
  template <class Base> type_builder& base() {
    static_assert(std::derived_from<object_type, Base> && std::derived_from<Base, meta::object>);
    if (committed_ || object_.base_type) {
      status_ = error::invalid_state;
      return *this;
    }
    object_.base_type = runtime_type_of<Base>();
    object_.upcast = [](void* p) -> void* {
      return static_cast<Base*>(static_cast<object_type*>(p));
    };
    return *this;
  }
  /** 随类型暂存能力及配置；校验失败由 commit 返回。 */
  template <cap::extension_contract C, class Model = cap::model<C, object_type>>
  type_builder& capability(typename cap::binding_detail::binding_data<C>::type data = {}) {
    if (!committed_ && status_.ok())
      status_ = stage_capability<C, Model>(extensions_, std::move(data));
    return *this;
  }
  /** 可信适配入口；Ops 的擦除函数必须接受该 builder 的实际对象类型。 */
  template <cap::extension_contract C>
  type_builder& capability(typename C::ops_type ops,
                           typename cap::binding_detail::binding_data<C>::type data = {})
    requires(
        !std::same_as<typename C::ops_type, typename cap::binding_detail::binding_data<C>::type>)
  {
    if (!committed_ && status_.ok())
      status_ = stage_ops<C>(extensions_, std::move(ops), std::move(data));
    return *this;
  }
  /** 按注册对象类型生成扩展；生成错误记录到 commit，不引入消费模块依赖。 */
  template <class Factory> type_builder& extend(Factory factory) {
    if (committed_ || status_.failed())
      return *this;
    auto extension = factory.template operator()<object_type>();
    if (!extension)
      status_ = extension.error();
    else
      status_ = extensions_.insert(std::move(*extension));
    return *this;
  }
  [[nodiscard]] error commit() {
    if (committed_)
      return error::invalid_state;
    auto registry = registry_.acquire();
    if (!registry)
      return registry.error();
    if (status_.failed())
      return status_;
    std::vector<property_definition> properties;
    std::vector<property_ops> bindings;
    properties.reserve(entries_.size());
    bindings.reserve(entries_.size());
    for (const auto& item : entries_) {
      properties.push_back({item.id, item.guid, item.access, item.name, item.extensions});
      bindings.push_back(item.binding);
    }
    if constexpr (std::derived_from<object_type, meta::object>)
      object_.as_object = [](void* p) -> meta::object* { return static_cast<object_type*>(p); };
    if constexpr (std::is_default_constructible_v<object_type>)
      object_.construct = []() -> ref<void> { return make_ref<object_type>(); };
    auto status = register_type<object_type>(*registry,
                                             {.guid = guid_,
                                              .schema_version = version_,
                                              .name = name_,
                                              .properties = properties,
                                              .object = object_,
                                              .extensions = extensions_},
                                             bindings);
    committed_ = status.ok();
    return status;
  }

private:
  template <class Value, auto Setter> static error write_property(void* owner, const void* input) {
    auto& object = *static_cast<object_type*>(owner);
    auto& value = *static_cast<const Value*>(input);
    using R = std::invoke_result_t<decltype(Setter), object_type&, const Value&>;
    if constexpr (std::is_void_v<R>) {
      std::invoke(Setter, object, value);
      return error::success;
    } else if constexpr (std::same_as<R, result<void>>) {
      auto status = std::invoke(Setter, object, value);
      return status ? error::success : status.error();
    } else
      return std::invoke(Setter, object, value);
  }
  template <auto Getter> static property_ops getter_ops() {
    using returned = std::invoke_result_t<decltype(Getter), const object_type&>;
    using property_type = std::remove_cvref_t<returned>;
    static_assert(!std::is_void_v<returned> && !std::is_rvalue_reference_v<returned>);
    property_ops ops;
    if constexpr (std::is_lvalue_reference_v<returned>)
      ops.const_borrow = [](const void* owner) -> const void* {
        return std::addressof(std::invoke(Getter, *static_cast<const object_type*>(owner)));
      };
    if constexpr (!std::is_reference_v<returned> && !std::is_void_v<property_type>) {
      ops.read_construct = [](const void* owner, void* destination) -> error {
        ::new (destination)
            property_type(std::invoke(Getter, *static_cast<const object_type*>(owner)));
        return error::success;
      };
    } else if constexpr (std::is_constructible_v<property_type, returned>) {
      ops.read_construct = [](const void* owner, void* destination) -> error {
        std::construct_at(static_cast<property_type*>(destination),
                          std::invoke(Getter, *static_cast<const object_type*>(owner)));
        return error::success;
      };
    }
    return ops;
  }
  template <cap::extension_contract C, class Model>
  static error stage_capability(meta::metadata& staged,
                                typename cap::binding_detail::binding_data<C>::type data) {
    using adapter = std::conditional_t<requires { Model::ops; }, Model,
                                       cap::binding_detail::traits_model<C, object_type, Model>>;
    static_assert(std::is_same_v<typename adapter::value_type, object_type>);
    static_assert(std::is_same_v<std::remove_cv_t<decltype(adapter::ops)>, typename C::ops_type>);
    return stage_ops<C>(staged, adapter::ops, std::move(data));
  }
  template <cap::extension_contract C>
  static error stage_ops(meta::metadata& staged, typename C::ops_type ops,
                         typename cap::binding_detail::binding_data<C>::type data) {
    const auto query = detail::ops_of<object_type>().query_static_capability;
    static_assert(cap::capability_ops<typename C::ops_type>);
    if (!ops.valid() || (query && query(cap::capability_id<C>())))
      return error::invalid_argument;
    return staged.insert(
        typename meta::type::capability_extension<C>{{std::move(ops), std::move(data)}});
  }
  template <class Extension> void add_extension(std::size_t index, Extension value) {
    if (committed_ || status_.failed())
      return;
    if (index >= entries_.size()) {
      status_ = error::invalid_state;
      return;
    }
    status_ = entries_[index].extensions.insert(std::move(value));
  }
  template <class Property>
  property_builder add(property_id id, std::string_view name, property_access access,
                       property_ops binding, property_borrow borrow = property_borrow::automatic) {
    const auto index = entries_.size();
    if (committed_ || status_.failed())
      return {*this, index};

    if ((borrow == property_borrow::copy && !binding.read_construct) ||
        (borrow == property_borrow::const_borrow && !binding.const_borrow) ||
        (borrow == property_borrow::mutable_borrow &&
         (!binding.borrow || access == property_access::read_only))) {
      status_ = error::invalid_argument;
      return {*this, index};
    }
    if (borrow == property_borrow::copy)
      binding.const_borrow = nullptr;
    if (borrow == property_borrow::copy || borrow == property_borrow::const_borrow)
      binding.borrow = nullptr;
    binding.allow_mutable_borrow = borrow == property_borrow::mutable_borrow;
    binding.access = &detail::ops_of<Property>();
    if (access == property_access::read_only) {
      binding.write = nullptr;
      binding.borrow = nullptr;
    }
    entries_.push_back({id, std::string(name),
                        type_identity<detail::scalar_storage<Property>>::guid(), access, binding});

    return {*this, index};
  }
  object_ops object_{};
  meta::metadata extensions_{};
  registration_target registry_;
  std::vector<entry> entries_;
  std::string name_;
  gneiss::guid guid_{};
  std::uint32_t version_ = 1;
  error status_ = error::success;
  bool committed_ = false;
};
GNEISS_META_API error extend_capabilities(const registry_ref&, type_id, const meta::metadata&);

/** 独立模块只暂存能力；commit 在注册表写锁内原子增补已有类型。 */
template <class T> class capability_builder {
  registration_target registry_;
  meta::metadata staged_;
  error status_ = error::success;
  bool committed_ = false;

public:
  explicit capability_builder(registry_builder& builder) noexcept : registry_(builder) {}
  explicit capability_builder(registry_ref registry) : registry_(std::move(registry)) {}
  template <cap::extension_contract C, class Model = cap::model<C, T>>
  capability_builder& capability(typename cap::binding_detail::binding_data<C>::type data = {}) {
    if (!committed_ && status_.ok())
      status_ = type_builder<T>::template stage_capability<C, Model>(staged_, std::move(data));
    return *this;
  }
  template <cap::extension_contract C>
  capability_builder& capability(typename C::ops_type ops,
                                 typename cap::binding_detail::binding_data<C>::type data = {})
    requires(
        !std::same_as<typename C::ops_type, typename cap::binding_detail::binding_data<C>::type>)
  {
    if (!committed_ && status_.ok())
      status_ = type_builder<T>::template stage_ops<C>(staged_, std::move(ops), std::move(data));
    return *this;
  }
  [[nodiscard]] error commit() {
    if (committed_)
      return error::invalid_state;
    auto registry = registry_.acquire();
    if (!registry)
      return registry.error();
    if (status_.failed())
      return status_;
    auto status = extend_capabilities(*registry, runtime_type_of<T>(), staged_);
    committed_ = status.ok();
    return status;
  }
};
} // namespace detail
namespace registration {
/** 显式加入原生身份索引；重复调用幂等，正式记录及其扩展保留。 */
template <class T>
  requires(!std::is_void_v<std::remove_cvref_t<T>>)
[[nodiscard]] error native_type(registry_builder& builder) {
  return detail::register_native(builder, detail::ops_of<std::remove_cvref_t<T>>());
}
template <class T> auto extend_type(registry_builder& builder) {
  return detail::capability_builder<std::remove_cvref_t<T>>{builder};
}
template <class T>
  requires(!std::is_enum_v<std::remove_cvref_t<T>>)
auto type(registry_builder& builder) noexcept {
  return detail::type_builder<T>{builder};
}
template <class E>
  requires std::is_enum_v<std::remove_cvref_t<E>>
auto enumeration(registry_builder& builder) noexcept {
  return detail::enum_builder<std::remove_cvref_t<E>>{builder};
}
/** 对已登记的 C++ 类型追加模块能力；未登记、重复或已冻结均返回错误。 */
template <class T> auto extend_type(registry_ref registry = default_registry()) {
  return detail::capability_builder<std::remove_cvref_t<T>>{std::move(registry)};
}
/** 注册非枚举类型；借用显式注册表，省略时使用默认表。 */
template <class T>
  requires(!std::is_enum_v<std::remove_cvref_t<T>>)
auto type() {
  return detail::type_builder<T>{};
}
template <class T>
  requires(!std::is_enum_v<std::remove_cvref_t<T>>)
auto type(registry_ref registry) noexcept {
  return detail::type_builder<T>{std::move(registry)};
}
/** 注册枚举显示项及类型元数据，不改变枚举的整数表示。 */
template <class E>
  requires std::is_enum_v<std::remove_cvref_t<E>>
auto enumeration() {
  return detail::enum_builder<std::remove_cvref_t<E>>{};
}
template <class E>
  requires std::is_enum_v<std::remove_cvref_t<E>>
auto enumeration(registry_ref registry) noexcept {
  return detail::enum_builder<std::remove_cvref_t<E>>{std::move(registry)};
}
}
}
