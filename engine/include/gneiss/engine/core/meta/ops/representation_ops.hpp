// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors
#pragma once

#include <algorithm>
#include <array>
#include <functional>
#include <gneiss/engine/core/meta/capabilities/binding.hpp>
#include <gneiss/engine/core/meta/ops/scalar_ops.hpp>
#include <optional>

namespace gneiss::meta::cap {
/** 固定类型表示；特化须在首次生成类型能力前可见，各编译单元保持一致。 */
template <class T> struct representation_traits {
  static constexpr bool enabled = false;
};
template <> struct representation_traits<guid> {
  using value_type = guid;
  static constexpr bool enabled = true;
  using representation_type = std::optional<std::string>;
  static representation_type encode(const guid& input) {
    return input ? representation_type{input.string()} : representation_type{};
  }
  static result<guid> decode(const representation_type& input) {
    if (!input)
      return guid{};
    auto id = guid::parse(*input);
    if (!id || id->string() != *input)
      return error::invalid_argument;
    return *id;
  }
};
namespace binding_detail {
template <class T> struct math_representation {
  using value_type = T;
  static constexpr bool enabled = true;
  using representation_type =
      std::array<float, decltype(math::components(std::declval<T&>()))::extent>;
  static representation_type encode(const T& input) {
    representation_type output;
    std::ranges::copy(math::components(input), output.begin());
    return output;
  }
  static T decode(const representation_type& input) {
    T output{};
    std::ranges::copy(input, math::components(output).begin());
    return output;
  }
};
}
template <>
struct representation_traits<math::vector2> : binding_detail::math_representation<math::vector2> {};
template <>
struct representation_traits<math::vector3> : binding_detail::math_representation<math::vector3> {};
template <>
struct representation_traits<math::vector4> : binding_detail::math_representation<math::vector4> {};
template <>
struct representation_traits<math::quaternion>
    : binding_detail::math_representation<math::quaternion> {};
template <>
struct representation_traits<math::matrix3> : binding_detail::math_representation<math::matrix3> {};
template <>
struct representation_traits<math::matrix4> : binding_detail::math_representation<math::matrix4> {};

/** 回调中的地址仅在调用期间有效；转换不修改已有实例，也不依赖注册数据。 */
struct representation_ops {
  using const_visitor = std::function<error(const void*, const type_ops&)>;
  using visitor = std::function<error(void*, const type_ops&)>;
  error (*encode)(const void*, const const_visitor&);
  error (*decode)(const visitor& read, const visitor& consume);
  [[nodiscard]] constexpr bool valid() const noexcept { return encode && decode; }
};
namespace binding_detail {
// 精确区分普通值与结果包装；optional 等可空表示本身不是错误状态。
template <class T, class Output, class Visitor>
error visit_representation(Output& output, const Visitor& visit) {
  if constexpr (std::is_same_v<Output, T>) {
    return visit(std::addressof(output), meta::detail::ops_of<T>());
  } else {
    static_assert(std::is_same_v<Output, result<T>>, "表示转换必须返回目标类型或 result<目标类型>");
    if (!output)
      return output.error();
    return visit(std::addressof(*output), meta::detail::ops_of<T>());
  }
}

}

template <class A> struct capability_model<representation, A> {
  using T = typename A::value_type;
  using R = typename A::representation_type;
  static_assert(!std::is_same_v<T, R>, "Representation must differ from its source");
  inline static constexpr representation_ops ops = [] {
    representation_ops output;
    output.encode = [](const void* source,
                       const representation_ops::const_visitor& visit) -> error {
      auto encoded = A::encode(*static_cast<const T*>(source));
      return binding_detail::visit_representation<R>(encoded, visit);
    };
    output.decode = [](const representation_ops::visitor& read,
                       const representation_ops::visitor& consume) -> error {
      R representation{};
      auto status = read(std::addressof(representation), meta::detail::ops_of<R>());
      if (status.failed())
        return status;
      auto decoded = A::decode(std::as_const(representation));
      return binding_detail::visit_representation<T>(decoded, consume);
    };
    return output;
  }();
};
}
