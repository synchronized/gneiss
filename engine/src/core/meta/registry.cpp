// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include <gneiss/engine/core/base/assert.hpp>
#include <gneiss/engine/core/base/error.hpp>
#include <gneiss/engine/core/base/string_name.hpp>
#include <gneiss/engine/core/base/utf8.hpp>
#include <gneiss/engine/core/meta/cap/enumeration.hpp>
#include <gneiss/engine/core/meta/cap/object.hpp>
#include <gneiss/engine/core/meta/ops/type_ops.hpp>
#include <gneiss/engine/core/meta/registration.hpp>
#include <gneiss/engine/core/meta/resolve.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <new>
#include <numeric>
#include <shared_mutex>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

namespace gneiss::meta {
namespace detail {
struct property_record {
  std::uint32_t id = 0U;
  gneiss::guid type_guid{};
  property_access access = property_access::read_write;
  string_name name;
  property_ops accessor{};
  gneiss::guid declaring_type{};
  gneiss::type_id declaring_id{};
  meta::metadata extensions{};
};

struct property_index {
  property_index() : properties(0), names(0) {}
  std::vector<const property_record*> properties;
  std::vector<std::size_t> names;

  error build(const std::vector<property_record>& declared, const property_index* base) {
    properties.reserve(declared.size() + (base ? base->properties.size() : 0));
    if (base)
      properties.insert(properties.end(), base->properties.begin(), base->properties.end());
    for (const auto& property : declared)
      properties.push_back(&property);
    std::ranges::sort(properties, {}, &property_record::id);
    if (std::ranges::adjacent_find(properties, {}, &property_record::id) != properties.end())
      return error::invalid_argument;
    names.resize(properties.size());
    std::iota(names.begin(), names.end(), std::size_t{0});
    auto name = [&](std::size_t index) { return properties[index]->name.view(); };
    std::ranges::sort(names, {}, name);
    return std::ranges::adjacent_find(names, {}, name) == names.end() ? error::success
                                                                      : error::invalid_argument;
  }
  void swap(property_index& other) noexcept {
    static_assert(noexcept(properties.swap(other.properties)) && noexcept(names.swap(other.names)));
    properties.swap(other.properties);
    names.swap(other.names);
  }
};

struct type_record {
  // MSVC 调试 STL 在空 vector 上也分配迭代器代理。计数构造允许该分配抛出。
  explicit type_record(const meta::metadata& metadata)
      : declared_properties(0), extensions(metadata), entries(0) {}

  gneiss::guid guid{};
  gneiss::type_id type_id{};
  std::uint32_t schema_version = 0;
  string_name name;
  std::vector<property_record> declared_properties;
  property_index index;
  object_ops object{};
  meta::metadata extensions{};
  bool enumeration = false;
  value_kind scalar = value_kind::invalid;
  std::vector<enum_entry> entries;
  const type_ops* native{};
};
struct type_factory {
  static meta::type make(registry_ref registry, const type_ops* access,
                         const type_record* record = nullptr) {
    meta::type out;
    out.registry_ = std::move(registry);
    out.access_ = access ? access : record ? record->native : nullptr;
    out.record_ = record;
    return out;
  }
};
}

namespace {
using detail::property_record;
using detail::type_record;

[[nodiscard]] bool is_valid_name(std::string_view text) noexcept {
  return text.find('\0') == std::string_view::npos && utf8::is_valid(text);
}

[[nodiscard]] bool is_valid_property_value(const value& value) noexcept {
  if (!is_scalar_value_kind(value.kind()))
    return false;
  return std::visit(
      [](const auto& item) noexcept {
        using type = std::decay_t<decltype(item)>;
        if constexpr (std::is_same_v<type, std::monostate>)
          return false;
        else if constexpr (std::is_floating_point_v<type>)
          return std::isfinite(item);
        else if constexpr (std::is_same_v<type, std::string>)
          return is_valid_name(item);
        else if constexpr (std::is_same_v<type, math::vector2>)
          return std::isfinite(item.x) && std::isfinite(item.y);
        else if constexpr (std::is_same_v<type, math::vector3>)
          return std::isfinite(item.x) && std::isfinite(item.y) && std::isfinite(item.z);
        else if constexpr (std::is_same_v<type, math::quaternion> ||
                           std::is_same_v<type, math::vector4>)
          return std::isfinite(item.x) && std::isfinite(item.y) && std::isfinite(item.z) &&
                 std::isfinite(item.w);
        else if constexpr (std::is_same_v<type, math::matrix3> ||
                           std::is_same_v<type, math::matrix4>)
          return std::ranges::all_of(math::components(item),
                                     [](float v) { return std::isfinite(v); });
        else
          return true;
      },
      value.payload);
}

bool valid_binding(const property_ops& ops) noexcept {
  return ops.access && (ops.const_borrow || ops.read_construct || ops.write) &&
         (!ops.borrow || ops.const_borrow) &&
         (!(ops.borrow && ops.write) || ops.allow_mutable_borrow) &&
         (!ops.read_construct ||
          (ops.access->size && ops.access->alignment && ops.access->destroy));
}

[[nodiscard]] bool validate_property(const property_definition& property) noexcept {
  return property.id.is_valid() &&
         (property.access == property_access::read_write ||
          property.access == property_access::read_only) &&
         !property.name.empty() &&
         property.name.size() <= std::numeric_limits<std::uint32_t>::max() &&
         is_valid_name(property.name);
}
[[nodiscard]] bool validate_type(const type_definition& desc) noexcept {
  if ((!desc.guid && !desc.type_id) || desc.schema_version == 0U || desc.name.empty() ||
      desc.name.size() > std::numeric_limits<std::uint32_t>::max() ||
      desc.properties.size() > std::numeric_limits<std::uint32_t>::max() ||
      !is_valid_name(desc.name) ||
      (desc.native && (desc.native->id != desc.type_id || desc.native->enumeration))) {
    return false;
  }
  for (std::size_t index = 0; index < desc.properties.size(); ++index) {
    if (!validate_property(desc.properties[index])) {
      return false;
    }
    for (std::size_t previous = 0; previous < index; ++previous) {
      const auto& left = desc.properties[previous];
      const auto& right = desc.properties[index];
      if (left.id == right.id || left.name == right.name) {
        return false;
      }
    }
  }
  return true;
}
[[nodiscard]] property_capabilities record_capabilities(const property_record& property) noexcept {
  const auto& ops = property.accessor;
  return ((ops.const_borrow || ops.read_construct) ? property_capabilities::readable
                                                   : property_capabilities::none) |
         ((ops.write || ops.borrow) ? property_capabilities::writable
                                    : property_capabilities::none);
}
[[nodiscard]] meta::type record_type(const registry_ref& registry,
                                     const property_record& property) {
  if (property.accessor.access)
    return detail::resolve_type(registry, *property.accessor.access);
  return resolve(registry, property.type_guid);
}

struct type_entry {
  const type_ops* native{};
  type_record* record{};
  gneiss::type_id id() const noexcept { return native ? native->id : record->type_id; }
  gneiss::guid guid() const noexcept {
    return record && record->guid ? record->guid : native ? native->guid : gneiss::guid{};
  }
};

struct type_indexes {
  std::map<type_id, type_entry> by_id;
  std::map<guid, type_entry> by_guid;

  template <class Key>
  static type_entry lookup(const std::map<Key, type_entry>& index, Key key) noexcept {
    const auto it = index.find(key);
    return it == index.end() ? type_entry{} : it->second;
  }
  type_entry find(type_id key) const noexcept { return lookup(by_id, key); }
  type_entry find(guid key) const noexcept { return lookup(by_guid, key); }

  // 两个键均完成分配后才替换旧值。任何异常只需撤销新建的 ID 槽。
  error include(type_entry entry) {
    const auto id = entry.id();
    if (!id && entry.native)
      return error::invalid_argument;
    const auto existing = find(id);
    if (existing.record && entry.record)
      return error::invalid_argument;
    if (!entry.record)
      entry.record = existing.record;
    if (entry.native && existing.native && entry.native->guid != existing.native->guid)
      return error::invalid_argument;
    if (entry.record && entry.record->native)
      entry.native = entry.record->native;
    else if (existing.native)
      entry.native = existing.native;
    if (entry.native && entry.record &&
        ((entry.native->guid && entry.record->guid && entry.native->guid != entry.record->guid) ||
         entry.native->enumeration != entry.record->enumeration ||
         (entry.record->enumeration && entry.native->scalar_kind() != entry.record->scalar)))
      return error::invalid_argument;
    const auto guid = entry.guid();
    auto guid_slot = by_guid.find(guid);
    if (guid_slot != by_guid.end() && (!id || guid_slot->second.id() != id))
      return error::invalid_argument;
    auto id_slot = by_id.end();
    bool inserted = false;
    if (id)
      std::tie(id_slot, inserted) = by_id.try_emplace(id);
    try {
      if (guid && guid_slot == by_guid.end())
        guid_slot = by_guid.try_emplace(guid).first;
    } catch (...) {
      if (inserted)
        by_id.erase(id_slot);
      throw;
    }
    if (id)
      id_slot->second = entry;
    if (guid)
      guid_slot->second = entry;
    return error::success;
  }
};
struct prepared_type {
  detail::property_index index;
  bool ready = false;
};

struct freeze_plan {
  explicit freeze_plan(const type_indexes& source) : identities(source) {}
  type_indexes identities;
  std::map<type_record*, prepared_type> types;
};
} // namespace

bool valid_scalar(const value& input) noexcept { return is_valid_property_value(input); }

class type_registry_state final : public std::enable_shared_from_this<type_registry_state> {
public:
  template <class Key> bool contains(Key key) const {
    std::shared_lock lock(mutex_);
    return indexes_.find(key).record != nullptr;
  }
  error register_native(const type_ops& native) {
    std::unique_lock lock(mutex_);
    return is_frozen_ ? error::invalid_state : indexes_.include({&native, nullptr});
  }
  error register_enum(const enum_definition& definition) {
    const auto id = definition.type_id;
    const auto kind = definition.kind;
    const auto entries = definition.entries;
    const auto* native = definition.native;
    if (!definition.name.empty() && !is_valid_name(definition.name))
      return error::invalid_argument;
    if (!id || entries.empty() || (kind != value_kind::int64 && kind != value_kind::uint64))
      return error::invalid_argument;
    if (native && (native->id != id || !native->enumeration || native->scalar_kind() != kind))
      return error::invalid_argument;
    for (std::size_t i = 0; i < entries.size(); ++i) {
      if (!is_valid_name(entries[i].name) || entries[i].data.kind() != kind)
        return error::invalid_argument;
      for (std::size_t j = 0; j < i; ++j)
        if (entries[j].name == entries[i].name || entries[j].data == entries[i].data)
          return error::invalid_argument;
    }
    std::unique_lock lock(mutex_);
    if (is_frozen_)
      return error::invalid_state;
    auto record = std::make_unique<type_record>(definition.extensions);
    record->type_id = id;
    record->native = native;
    record->guid = definition.guid;
    record->name = string_name{definition.name};
    record->schema_version = definition.schema_version;
    record->enumeration = true;
    record->scalar = kind;
    record->entries.reserve(entries.size());
    for (const auto& entry : entries)
      record->entries.push_back({string_name{entry.name}.view(), entry.data});
    return add_record(std::move(record));
  }

  [[nodiscard]] error register_type(const type_definition& desc,
                                    std::span<const property_ops> bindings = {}) {
    if (!validate_type(desc)) {
      return error::invalid_argument;
    }
    for (std::size_t i = 0; i < desc.properties.size(); ++i) {
      if (!desc.properties[i].type_guid &&
          (bindings.size() != desc.properties.size() || !bindings[i].access ||
           (bindings[i].access->kind() != type_kind::object &&
            bindings[i].access->kind() != type_kind::sequence &&
            bindings[i].access->kind() != type_kind::associative &&
            bindings[i].access->kind() != type_kind::optional &&
            bindings[i].access->kind() != type_kind::reference &&
            bindings[i].access->kind() != type_kind::variant)))
        return error::invalid_argument;
    }
    if (!bindings.empty()) {
      if (bindings.size() != desc.properties.size())
        return error::invalid_argument;
      for (std::size_t i = 0; i < bindings.size(); ++i) {
        const auto& binding = bindings[i];
        if (!valid_binding(binding) || (desc.properties[i].access == property_access::read_only &&
                                        (binding.write || binding.borrow)))
          return error::invalid_argument;
      }
    }

    std::unique_lock lock(mutex_);
    if (is_frozen_) {
      return error::invalid_state;
    }
    auto record = std::make_unique<type_record>(desc.extensions);
    record->guid = desc.guid;
    record->type_id = desc.type_id;
    record->native = desc.native;
    record->schema_version = desc.schema_version;
    record->name = string_name{desc.name};
    record->object = desc.object;
    record->declared_properties.reserve(desc.properties.size());
    for (const auto& property : desc.properties) {
      record->declared_properties.push_back({.id = property.id.get(),
                                             .type_guid = property.type_guid,
                                             .access = property.access,
                                             .name = string_name{property.name},
                                             .accessor = {},
                                             .declaring_type = desc.guid,
                                             .declaring_id = desc.type_id,
                                             .extensions = property.extensions});
    }
    for (std::size_t i = 0; i < bindings.size(); ++i) {
      const auto& binding = bindings[i];
      record->declared_properties[i].accessor = binding;
    }
    return add_record(std::move(record));
  }

  error extend_capabilities(type_id id, const meta::metadata& staged) {
    std::unique_lock lock(mutex_);
    if (is_frozen_)
      return error::invalid_state;
    auto* record = indexes_.find(id).record;
    return record ? record->extensions.append(staged) : error::not_found;
  }
  [[nodiscard]] error freeze() {
    std::unique_lock lock(mutex_);
    if (is_frozen_) {
      return error::success;
    }
    freeze_plan prepared{indexes_};
    auto status = prepare_freeze(prepared);
    if (status.failed())
      return status;
    commit_freeze(prepared);
    is_frozen_.store(true, std::memory_order_release);
    return error::success;
  }

  [[nodiscard]] bool is_frozen() const noexcept {
    return is_frozen_.load(std::memory_order_acquire);
  }
  friend type_range registered_types(const registry_ref&) noexcept;

  meta::type resolve_access(const type_ops& access) const {
    std::shared_lock lock(mutex_);
    const auto* record = is_frozen_ ? indexes_.find(access.id).record : nullptr;
    return detail::type_factory::make(
        owner(), &access, record && record->enumeration == access.enumeration ? record : nullptr);
  }

  template <class Key> meta::type lookup_type(Key key) const {
    std::shared_lock lock(mutex_);
    if (!is_frozen_)
      return {};
    const auto entry = indexes_.find(key);
    return entry.native || entry.record
               ? detail::type_factory::make(owner(), entry.native, entry.record)
               : meta::type{};
  }

private:
  error prepare_freeze(freeze_plan& prepared) const {
    // 链上的条目已建槽但尚未完成；再次遇到它即为环。完成的基类索引可由多个派生类共享读取。
    std::vector<decltype(prepared.types)::iterator> chain(0);
    for (const auto& type : types_) {
      const detail::property_index* base_index = nullptr;
      auto* current = type.get();
      for (;;) {
        auto [slot, inserted] = prepared.types.try_emplace(current);
        if (!inserted) {
          if (!slot->second.ready)
            return error::invalid_argument;
          base_index = &slot->second.index;
          break;
        }
        chain.push_back(slot);
        if (!current->object.base_type)
          break;
        if (!current->object.upcast)
          return error::invalid_argument;
        current = indexes_.find(current->object.base_type).record;
        if (!current || current->enumeration)
          return error::not_found;
      }
      while (!chain.empty()) {
        auto& [record, item] = *chain.back();
        chain.pop_back();
        auto status = item.index.build(record->declared_properties, base_index);
        if (status.failed())
          return status;
        item.ready = true;
        base_index = &item.index;
      }
      for (const auto& property : type->declared_properties) {
        const auto* access = property.accessor.access;
        if (!access)
          continue;
        if (access->kind() != type_kind::scalar && access->guid != property.type_guid)
          return error::invalid_argument;
        auto status = prepared.identities.include({access, nullptr});
        if (status.failed())
          return status;
        status = detail::visit_type_leaves(*access, [&](const type_ops& leaf) {
          const auto* record = indexes_.find(leaf.id).record;
          if (leaf.enumeration)
            return !record || (record->enumeration && record->scalar == leaf.scalar_kind())
                       ? error::success
                       : error::invalid_argument;
          if (leaf.kind() != type_kind::object)
            return error::success;
          if (!record)
            return leaf.representation ? error::success : error::not_found;
          // 缺少静态 GUID 的原生类型可在正式登记时指定 GUID，叶类型已按运行时 ID 命中。
          return !record->enumeration && (!leaf.guid || record->guid == leaf.guid)
                     ? error::success
                     : error::invalid_argument;
        });
        if (status.failed())
          return status;
      }
    }
    return error::success;
  }

  void commit_freeze(freeze_plan& prepared) noexcept {
    for (auto& [record, item] : prepared.types) {
      record->index.swap(item.index);
      if (record->type_id) {
        const auto entry = prepared.identities.find(record->type_id);
        record->native = entry.native;
        record->guid = entry.guid();
      }
    }
    static_assert(noexcept(indexes_.by_id.swap(prepared.identities.by_id)) &&
                  noexcept(indexes_.by_guid.swap(prepared.identities.by_guid)));
    indexes_.by_id.swap(prepared.identities.by_id);
    indexes_.by_guid.swap(prepared.identities.by_guid);
  }

  registry_ref owner() const {
    return std::const_pointer_cast<type_registry_state>(shared_from_this());
  }
  error add_record(std::unique_ptr<type_record> record) {
    // 先转交所有权；索引插入失败时撤回记录。
    auto* added = record.get();
    types_.push_back(std::move(record));
    try {
      auto status = indexes_.include({added->native, added});
      if (status.failed())
        types_.pop_back();
      return status;
    } catch (...) {
      types_.pop_back();
      throw;
    }
  }

  mutable std::shared_mutex mutex_;
  std::vector<std::unique_ptr<type_record>> types_;
  type_indexes indexes_;
  // 旧入口可以共享构建中的表；范围查询 acquire 成功后才读取永不再扩容的 types_。
  std::atomic<bool> is_frozen_{false};
};

registry_ref default_registry() {
  static const registry_ref registry = std::make_shared<type_registry_state>();
  return registry;
}

type_kind type::kind() const noexcept {
  return access_   ? access_->kind()
         : record_ ? (record_->enumeration ? type_kind::scalar : type_kind::object)
                   : type_kind::invalid;
}
bool type::is_enum() const noexcept {
  return access_ ? access_->enumeration : record_ && record_->enumeration;
}
gneiss::type_id type::id() const noexcept {
  return access_ ? access_->id : record_ ? record_->type_id : gneiss::type_id{};
}
gneiss::guid type::guid() const noexcept {
  return record_ ? record_->guid : access_ ? access_->guid : gneiss::guid{};
}
value_kind type::scalar_kind() const noexcept {
  return access_ ? access_->scalar_kind() : record_ ? record_->scalar : value_kind::invalid;
}
std::span<const enum_entry>
cap::enumeration_metadata_ops::entries(const meta::type& target) noexcept {
  return target.record_ ? std::span<const enum_entry>{target.record_->entries}
                        : std::span<const enum_entry>{};
}
const property_ops* property::binding() const noexcept {
  return record_ ? &record_->accessor : nullptr;
}
property cap::object_metadata_ops::find_property(const meta::type& description,
                                                 property_id property) noexcept {
  if (description.kind() != type_kind::object)
    return {};
  if (!description.record_)
    return {};
  const auto found = std::ranges::lower_bound(description.record_->index.properties, property.get(),
                                              {}, &property_record::id);
  if (found == description.record_->index.properties.end() || (*found)->id != property.get())
    return {};
  return meta::property{description.registry_, *found};
}
property cap::object_metadata_ops::find_property(const meta::type& description,
                                                 std::string_view name) noexcept {
  if (description.kind() != type_kind::object)
    return {};
  if (!description.record_)
    return {};
  const auto found = std::ranges::lower_bound(
      description.record_->index.names, name, {}, [&](std::size_t index) -> std::string_view {
        return description.record_->index.properties[index]->name.view();
      });
  if (found == description.record_->index.names.end() ||
      description.record_->index.properties[*found]->name != name)
    return {};
  return meta::property{description.registry_, description.record_->index.properties[*found]};
}
property_range cap::object_metadata_ops::properties(const meta::type& description) noexcept {
  if (description.kind() != type_kind::object || !description.record_)
    return {};
  return property_range{description.registry_, description.record_->index.properties.data(),
                        description.record_->index.properties.size()};
}
bool operator==(const type& left, const type& right) noexcept {
  if (!left || !right)
    return bool(left) == bool(right);
  if (left.registry_ != right.registry_)
    return false;
  if (left.id() || right.id())
    return left.id() == right.id();
  return left.guid() == right.guid();
}
const void* type::extension(gneiss::type_id key) const noexcept {
  return record_ ? record_->extensions.find(key) : nullptr;
}
const void* type::native_capability(gneiss::type_id key) const noexcept {
  return access_ && access_->query_static_capability ? access_->query_static_capability(key)
                                                     : nullptr;
}
const void* property::extension(gneiss::type_id key) const noexcept {
  return record_ ? record_->extensions.find(key) : nullptr;
}
std::uint32_t type::schema_version() const noexcept {
  return record_ ? record_->schema_version : 0;
}
std::string_view type::name() const noexcept {
  return record_ ? record_->name.view() : std::string_view{};
}
meta::type resolve(const registry_ref& registry, gneiss::type_id id) {
  return registry ? registry->lookup_type(id) : meta::type{};
}
meta::type resolve(const registry_ref& registry, gneiss::guid id) {
  return registry ? registry->lookup_type(id) : meta::type{};
}
meta::type resolve(const registry_ref& registry, const meta::type& source) {
  if (source.access_)
    return detail::resolve_type(registry, *source.access_);
  return registry == source.registry_ ? source : meta::type{};
}
namespace detail {
meta::type resolve_type(const registry_ref& registry, const type_ops& access) {
  return registry ? registry->resolve_access(access) : type_factory::make({}, &access);
}
}
error detail::register_native(const registry_ref& registry, const type_ops& native) {
  return registry ? registry->register_native(native) : error::invalid_handle;
}
error detail::register_native(registry_builder& builder, const type_ops& native) {
  return builder.state_ ? builder.state_->register_native(native) : error::invalid_state;
}
registry_builder::registry_builder() : state_(create_registry()) {}
bool registry_builder::contains(gneiss::type_id id) const { return state_ && state_->contains(id); }
bool registry_builder::contains(gneiss::guid id) const { return state_ && state_->contains(id); }
result<registry_ref> registry_builder::freeze() & {
  static_assert(std::is_nothrow_constructible_v<result<registry_ref>, registry_ref&&>);
  if (!state_)
    return error::invalid_state;
  auto status = state_->freeze();
  if (status.failed())
    return status;
  return std::move(state_);
}
error register_type(registry_builder& builder, const type_definition& definition,
                    std::span<const property_ops> bindings) {
  return builder.state_ ? builder.state_->register_type(definition, bindings)
                        : error::invalid_state;
}
error register_enum(registry_builder& builder, const enum_definition& definition) {
  return builder.state_ ? builder.state_->register_enum(definition) : error::invalid_state;
}

registry_ref create_registry() { return std::make_shared<type_registry_state>(); }
error register_enum(const registry_ref& state, const enum_definition& definition) {
  return state ? state->register_enum(definition) : error::invalid_handle;
}
error register_type(const registry_ref& state, const type_definition& desc) {
  return state ? state->register_type(desc) : error::invalid_handle;
}
error register_type(const registry_ref& state, const type_definition& desc,
                    std::span<const property_ops> bindings) {
  return state ? state->register_type(desc, bindings) : error::invalid_handle;
}

error detail::extend_capabilities(const registry_ref& state, type_id id,
                                  const meta::metadata& staged) {
  return state ? state->extend_capabilities(id, staged) : error::invalid_handle;
}
error freeze(const registry_ref& state) { return state ? state->freeze() : error::invalid_handle; }
bool is_frozen(const registry_ref& state) {
  GNEISS_ASSERT(state, "查询冻结状态要求有效注册表");
  return state->is_frozen();
}

property property_range::iterator::operator*() const noexcept {
  return property{registry_, records_[index_]};
}
property_id property::id() const noexcept {
  return record_ ? property_id{record_->id} : property_id{};
}
std::string_view property::name() const noexcept {
  return record_ ? record_->name.view() : std::string_view{};
}
meta::type property::declaring_type() const noexcept {
  if (!record_)
    return {};
  return record_->declaring_id ? resolve(registry_, record_->declaring_id)
                               : resolve(registry_, record_->declaring_type);
}
meta::type property::type() const {
  return record_ ? record_type(registry_, *record_) : meta::type{};
}

property_capabilities property::capabilities() const noexcept {
  return record_ ? record_capabilities(*record_) : property_capabilities::none;
}
}

namespace gneiss::meta {
property property_range::operator[](std::size_t index) const noexcept {
  return property{registry_, records_[index]};
}
}

namespace gneiss::meta {
meta::type cap::object_metadata_ops::base_type(const meta::type& description) {
  return description.record_ && description.record_->object.base_type
             ? resolve(description.registry_, description.record_->object.base_type)
             : meta::type{};
}
bool cap::object_metadata_ops::can_construct(const meta::type& description) noexcept {
  return description.record_ && description.record_->object.construct;
}
result<ref<void>> cap::object_metadata_ops::construct(const meta::type& description) {
  if (!can_construct(description))
    return error::unsupported;
  auto owner = description.record_->object.construct();
  GNEISS_ASSERT(owner, "对象构造器必须返回存储，分配失败通过异常传播");
  return owner;
}
result<const void*> cap::object_metadata_ops::cast_address(const meta::type& description,
                                                           meta::type target, const void* address) {
  if (!description || !target || description.registry_ != target.registry_)
    return error::invalid_argument;
  auto current = description;
  for (std::size_t depth = 0; depth <= 64; ++depth) {
    if (current == target)
      return address;
    if (!current.record_)
      return error::unsupported;
    const auto& ops = current.record_->object;
    if (target.id() == runtime_type_of<meta::object>()) {
      if (!ops.as_object)
        return error::unsupported;
      return address ? static_cast<const void*>(ops.as_object(const_cast<void*>(address)))
                     : nullptr;
    }
    if (!ops.base_type || !ops.upcast)
      return error::invalid_argument;
    if (address)
      address = ops.upcast(const_cast<void*>(address));
    current = resolve(description.registry_, ops.base_type);
    if (!current)
      return error::not_found;
  }
  return error::invalid_state;
}
}

namespace gneiss::meta {
type_range registered_types(const registry_ref& registry) noexcept {
  if (!registry || !registry->is_frozen())
    return {};
  return {registry, registry->types_.data(), registry->types_.size()};
}
meta::type type_range::operator[](std::size_t index) const noexcept {
  GNEISS_ASSERT(index < size_, "类型范围下标必须有效");
  return detail::type_factory::make(registry_, nullptr, records_[index].get());
}
meta::type type_range::iterator::operator*() const noexcept {
  return detail::type_factory::make(registry_, nullptr, records_[index_].get());
}
}
