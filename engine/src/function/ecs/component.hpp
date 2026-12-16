// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include "function/ecs/commands.hpp"
#include "infrastructure/reflection/components.hpp"
#include <caors/async/completion.h>
#include <caors/meta/value/any_ref.h>
namespace gneiss::asset {
class manager;
}

namespace gneiss::ecs {
// 作者描述用独立类型注册。原生借用只读，强更新在结构窗口内准备和提交。
class component_adapter {
  using descriptor = component_catalog::descriptor;
  using value = caors::meta::const_any_ref;
  using visitor = caors::unique_function<void(value)>;

public:
  using installer = caors::unique_function<bool(transaction&, transaction::pending)>;

private:
  using preparation = caors::task<std::optional<installer>> (*)(const caors::serialization::plan&,
                                                                const caors::value&,
                                                                asset::manager&, std::uint32_t);
  preparation prepare_{};
  bool (*restore_)(transaction&, transaction::pending, const caors::serialization::plan&,
                   const caors::value&){};
  bool (*install_)(transaction&, transaction::pending, value){};
  bool (*update_)(transaction&, stamp, value){};
  bool (*remove_)(transaction&, stamp){};
  std::optional<stamp> (*version_)(const storage&, entity_id){};
  bool (*capture_)(storage&, entity_id, caors::meta::type, visitor&){};
  bool (*inspect_)(storage&, entity_id, caors::meta::type, visitor&){};
  static bool valid(const descriptor& entry) {
    return entry.type && entry.ops.adapter() && entry.type.id() == entry.ops.type() &&
           entry.description && entry.description.id() == entry.ops.description();
  }
  static bool matches(const descriptor& entry, value source) {
    return source && entry.description.same_context_type(source.get_type());
  }
  template <class T> static bool validate(const typename component_traits<T>::description& d) {
    if constexpr (requires { component_traits<T>::validate(d); })
      return component_traits<T>::validate(d);
    else
      return true;
  }
  template <class T> static component_adapter make() {
    component_adapter table;
    using traits = component_traits<T>;
    using D = typename traits::description;
    if constexpr (requires(D d, asset::manager& assets, std::uint32_t profile) {
                    traits::prepare_async(std::move(d), assets, profile);
                  }) {
      table.prepare_ = [](const caors::serialization::plan& plan, const caors::value& source,
                          asset::manager& assets,
                          std::uint32_t profile) -> caors::task<std::optional<installer>> {
        D d{};
        if (!plan.restore_into(caors::meta::make_any_ref(plan.root_type(), d), source) ||
            !validate<T>(d))
          co_return std::nullopt;
        auto candidate = co_await traits::prepare_async(std::move(d), assets, profile);
        if (!candidate)
          co_return std::nullopt;
        co_return installer{
            [v = std::move(*candidate)](transaction& tx, transaction::pending id) mutable {
              return tx.emplace<T>(id, std::move(v));
            }};
      };
    } else if constexpr (std::is_move_constructible_v<D> && std::is_constructible_v<T, D&&> &&
                         std::is_default_constructible_v<D>) {
      table.restore_ = [](transaction& tx, transaction::pending id,
                          const caors::serialization::plan& plan, const caors::value& source) {
        D d{};
        if (!plan.restore_into(caors::meta::make_any_ref(plan.root_type(), d), source) ||
            !validate<T>(d))
          return false;
        return tx.emplace<T>(id, std::move(d));
      };
    }
    if constexpr (std::is_copy_constructible_v<D> && std::is_constructible_v<T, D&&>) {
      table.install_ = [](transaction& tx, transaction::pending id, value source) {
        auto* v = source.try_cast<D>();
        return v && validate<T>(*v) && tx.emplace<T>(id, *v);
      };
    }
    if constexpr (requires(const T& current, const D& description) {
                    traits::prepare_update(current, description);
                  }) {
      // 领域须明确承诺隔离准备和无失败提交；不能从可编译性推断强保证。
      if constexpr (requires { requires traits::atomic_update; } &&
                    std::is_copy_constructible_v<D>) {
        table.update_ = [](transaction& tx, stamp expected, value source) {
          auto* v = source.try_cast<D>();
          return v && validate<T>(*v) && tx.update<T>(expected, *v);
        };
      }
    } else if constexpr (std::is_same_v<T, D> && !managed<T> && std::is_copy_constructible_v<T> &&
                         std::is_nothrow_move_assignable_v<T>) {
      table.update_ = [](transaction& tx, stamp expected, value source) {
        auto* v = source.try_cast<T>();
        return v && validate<T>(*v) && tx.replace(expected, *v);
      };
    }
    if constexpr (requires(const T& current) { traits::capture(current); }) {
      table.capture_ = [](storage& data, entity_id id, caors::meta::type type, visitor& visit) {
        return data.inspect<T>(id, [&](const T& current) {
          const D result = traits::capture(current);
          visit(caors::meta::make_any_ref(type, result));
        });
      };
    }
    table.remove_ = [](transaction& tx, stamp expected) { return tx.remove<T>(expected); };
    table.version_ = [](const storage& data, entity_id id) { return data.version<T>(id); };
    table.inspect_ = [](storage& data, entity_id id, caors::meta::type type, visitor& visit) {
      return data.inspect<T>(id, [&](const T& v) { visit(caors::meta::make_any_ref(type, v)); });
    };
    if constexpr (std::is_same_v<T, D>)
      if (!table.capture_)
        table.capture_ = table.inspect_;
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
    ops.description_ = caors::type_id_of<typename component_traits<T>::description>();
    ops.role_ = role;
    ops.persistent_ = persistent;
    return ops;
  }
  static preparation preparation_for(const descriptor& entry) {
    return valid(entry) && entry.ops.persistent() ? entry.ops.adapter()->prepare_ : nullptr;
  }
  // 由冻结描述计划恢复拥有型候选，按记录顺序保留实际安装身份供持久地址复核。
  static bool restore(const descriptor& entry, transaction& tx, transaction::pending target,
                      const caors::serialization::plan& plan, const caors::value& source,
                      installer* candidate = nullptr) {
    if (!valid(entry) || !entry.ops.persistent() ||
        !entry.description.same_context_type(plan.root_type()))
      return tx.valid_ = false;
    auto* table = entry.ops.adapter();
    if (table->prepare_ ? (!candidate || !(*candidate)(tx, target))
                        : (!table->restore_ || !table->restore_(tx, target, plan, source)))
      return tx.valid_ = false;
    tx.steps_.back().track = table->version_;
    return true;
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
  static bool capture(const descriptor& entry, storage& data, entity_id id, F&& fn) {
    if (!valid(entry) || !entry.ops.adapter()->capture_)
      return false;
    visitor visit{std::forward<F>(fn)};
    return entry.ops.adapter()->capture_(data, id, entry.description, visit);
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
