// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#pragma once
#include <caors/base/result.h>
#include <caors/identity/type_id.h>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <type_traits>
#include <vector>

namespace gneiss::asset::tools {
enum class problem {
  missing_port,
  wrong_type,
  cycle,
  shared_consume,
  invalid_input,
  duplicate,
  invalid_output,
  oversized,
  cancelled
};
template <class T> using outcome = caors::result<T, problem>;

// 每个阶段输出一个拥有型值，可扇出到多个只读端口。只有独占端口允许传入右值。
template <class Context> class pipeline {
public:
  using id = std::size_t;

private:
  using storage = std::vector<std::shared_ptr<void>>;
  struct port {
    caors::type_id type;
    bool consume;
  };
  struct node {
    caors::type_id type;
    std::vector<port> ports;
    std::vector<id> sources;
    std::function<outcome<std::shared_ptr<void>>(const Context&, storage&, std::span<const id>)>
        call;
  };
  std::vector<node> nodes_;
  template <class T> static T input(storage& values, id source) {
    return static_cast<T>(*static_cast<std::remove_cvref_t<T>*>(values[source].get()));
  }

public:
  template <class Out, class... Args>
  id add(outcome<Out> (*fn)(const Context&, Args...), std::vector<id> sources = {}) {
    static_assert(
        ((std::is_rvalue_reference_v<Args> ||
          (std::is_lvalue_reference_v<Args> && std::is_const_v<std::remove_reference_t<Args>>)) &&
         ...));
    if (!fn)
      return nodes_.max_size();
    auto invoke = [fn](const Context& ctx, storage& values,
                       std::span<const id> edges) -> outcome<std::shared_ptr<void>> {
      auto result = [&]<std::size_t... I>(std::index_sequence<I...>) {
        return fn(ctx, input<Args>(values, edges[I])...);
      }(std::index_sequence_for<Args...>{});
      if (!result)
        return caors::unexpected{result.error()};
      return std::shared_ptr<void>{std::make_shared<Out>(std::move(*result))};
    };
    nodes_.push_back(
        {caors::type_id_of<Out>(),
         {{caors::type_id_of<std::remove_cvref_t<Args>>(), std::is_rvalue_reference_v<Args>}...},
         std::move(sources),
         invoke});
    return nodes_.size() - 1;
  }
  template <class Out> class plan {
    friend class pipeline;
    std::vector<node> nodes_;
    std::vector<id> order_;
    std::vector<std::size_t> uses_;
    id output_;
    plan(const pipeline& definition, id output)
        : nodes_(definition.nodes_), uses_(nodes_.size()), output_(output) {}

  public:
    outcome<Out> run(const Context& ctx) const {
      storage values(nodes_.size());
      auto remaining = uses_;
      for (auto n : order_) {
        const auto& step = nodes_[n];
        auto value = step.call(ctx, values, step.sources);
        if (!value)
          return caors::unexpected{value.error()};
        values[n] = std::move(*value);
        for (auto source : step.sources)
          if (!--remaining[source])
            values[source].reset();
      }
      return std::move(*static_cast<Out*>(values[output_].get()));
    }
  };
  template <class Out> outcome<plan<Out>> resolve(id output) const {
    if (output >= nodes_.size())
      return caors::unexpected{problem::missing_port};
    if (nodes_[output].type != caors::type_id_of<Out>())
      return caors::unexpected{problem::wrong_type};
    plan<Out> resolved(*this, output);
    std::vector<std::vector<id>> next(nodes_.size());
    std::vector<std::size_t> degree(nodes_.size());
    std::vector<bool> consumes(nodes_.size());
    for (id i = 0; i < nodes_.size(); ++i) {
      auto& n = nodes_[i];
      if (n.sources.size() != n.ports.size())
        return caors::unexpected{problem::missing_port};
      for (id j = 0; j < n.sources.size(); ++j) {
        auto src = n.sources[j];
        if (src >= nodes_.size())
          return caors::unexpected{problem::missing_port};
        if (nodes_[src].type != n.ports[j].type)
          return caors::unexpected{problem::wrong_type};
        if (n.ports[j].consume)
          consumes[src] = true;
        ++resolved.uses_[src];
        next[src].push_back(i);
      }
      degree[i] = n.sources.size();
      if (!degree[i])
        resolved.order_.push_back(i);
    }
    for (id i = 0; i < resolved.order_.size(); ++i)
      for (auto dst : next[resolved.order_[i]])
        if (!--degree[dst])
          resolved.order_.push_back(dst);
    if (resolved.order_.size() != nodes_.size())
      return caors::unexpected{problem::cycle};
    for (id i = 0; i < nodes_.size(); ++i) {
      if (consumes[i] && resolved.uses_[i] != 1)
        return caors::unexpected{problem::shared_consume};
      if ((i == output) != (resolved.uses_[i] == 0))
        return caors::unexpected{problem::missing_port};
    }
    return resolved;
  }
};
}
