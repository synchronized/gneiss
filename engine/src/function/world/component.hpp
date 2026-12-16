// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include "function/world/commands.hpp"
#include "resource/reflection/components.hpp"
#include <caors/meta/value/any_ref.h>

namespace gneiss::ecs {
// 默认描述即组件值。只为能安全复制描述、无失败移动的类型生成更新操作。
class component_adapter {
  using descriptor = component_catalog::descriptor;
  using value = caors::meta::const_any_ref;
  using visitor = caors::unique_function<void(value)>;
  bool (*install_)(transaction&, transaction::pending, value){};
  bool (*update_)(transaction&, stamp, value){};
  bool (*remove_)(transaction&, stamp){};
  std::optional<stamp> (*version_)(const storage&, entity_id){};
  bool (*inspect_)(storage&, entity_id, caors::meta::type, visitor&){};
  static bool valid(const descriptor& entry) {
    return entry.type && entry.ops.adapter() && entry.type.id() == entry.ops.type();
  }
  static bool matches(const descriptor& entry, value source) {
    return source && entry.type.same_context_type(source.get_type());
  }
  template <class T> static component_adapter make() {
    component_adapter table;
    if constexpr (std::is_copy_constructible_v<T> && std::is_nothrow_move_constructible_v<T> &&
                  std::is_nothrow_move_assignable_v<T>) {
      table.install_ = [](transaction& tx, transaction::pending id, value source) {
        auto* v = source.try_cast<T>();
        return v && tx.install(id, *v);
      };
      table.update_ = [](transaction& tx, stamp expected, value source) {
        auto* v = source.try_cast<T>();
        return v && tx.replace(expected, *v);
      };
    }
    table.remove_ = [](transaction& tx, stamp expected) { return tx.remove<T>(expected); };
    table.version_ = [](const storage& data, entity_id id) { return data.version<T>(id); };
    table.inspect_ = [](storage& data, entity_id id, caors::meta::type type, visitor& visit) {
      return data.inspect<T>(id, [&](const T& v) { visit(caors::meta::make_any_ref(type, v)); });
    };
    return table;
  }

public:
  template <class T>
  static component_ops describe(component_role role = component_role::runtime,
                                bool persistent = false) {
    static const auto table = make<T>();
    component_ops ops;
    ops.adapter_ = &table;
    ops.type_ = caors::type_id_of<T>();
    ops.role_ = role;
    ops.persistent_ = persistent;
    return ops;
  }
  static bool install(const descriptor& entry, transaction& tx, transaction::pending target,
                      value source) {
    if (!valid(entry))
      return tx.valid_ = false;
    auto op = entry.ops.adapter()->install_;
    if (op && matches(entry, source) && op(tx, target, source))
      return true;
    return tx.valid_ = false;
  }
  static bool update(const descriptor& entry, transaction& tx, stamp expected, value source) {
    if (!valid(entry))
      return tx.valid_ = false;
    auto op = entry.ops.adapter()->update_;
    if (op && matches(entry, source) && op(tx, expected, source))
      return true;
    return tx.valid_ = false;
  }
  static bool remove(const descriptor& entry, transaction& tx, stamp expected) {
    if (!valid(entry))
      return tx.valid_ = false;
    return entry.ops.adapter()->remove_(tx, expected);
  }
  static auto version(const descriptor& entry, const storage& data, entity_id id) {
    if (!valid(entry))
      return std::optional<stamp>{};
    return entry.ops.adapter()->version_(data, id);
  }
  template <class F>
  static bool inspect(const descriptor& entry, storage& data, entity_id id, F&& fn) {
    if (!valid(entry))
      return false;
    visitor visit{std::forward<F>(fn)};
    return entry.ops.adapter()->inspect_(data, id, entry.type, visit);
  }
};
}
