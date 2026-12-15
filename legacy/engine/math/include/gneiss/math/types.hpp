// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors
//
#pragma once

// 所有模块通过此入口使用相同配置，不允许改变数学对象布局。
#if defined(GLM_FORCE_LEFT_HANDED) || defined(GLM_FORCE_QUAT_DATA_WXYZ) ||                         \
    defined(GLM_FORCE_DEFAULT_ALIGNED_GENTYPES)
#error "Gneiss math configuration mismatch"
#endif
#define GLM_FORCE_CTOR_INIT
#define GLM_FORCE_SIZE_T_LENGTH
#define GLM_FORCE_DEPTH_ZERO_TO_ONE
#include <gneiss/base/type_identity.hpp>

#include <array>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <glm/mat3x3.hpp>
#include <glm/mat4x4.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>
#include <span>

namespace gneiss::math {
using vector2 = glm::vec<2, float, glm::packed_highp>;
using vector3 = glm::vec<3, float, glm::packed_highp>;
using vector4 = glm::vec<4, float, glm::packed_highp>;
using quaternion = glm::qua<float, glm::packed_highp>;
using matrix3 = glm::mat<3, 3, float, glm::packed_highp>;
using matrix4 = glm::mat<4, 4, float, glm::packed_highp>;
/** 文件和旧属性的 xyzw 顺序；与 GLM 的 wxyz 构造顺序分开。 */
[[nodiscard]] constexpr quaternion quaternion_xyzw(float x, float y, float z, float w) noexcept {
  return {w, x, y, z};
}
template <glm::length_t N> auto components(glm::vec<N, float, glm::packed_highp>& v) noexcept {
  return std::span<float, N>{glm::value_ptr(v), N};
}
template <glm::length_t N>
auto components(const glm::vec<N, float, glm::packed_highp>& v) noexcept {
  return std::span<const float, N>{glm::value_ptr(v), N};
}
inline auto components(quaternion& v) noexcept { return std::span<float, 4>{glm::value_ptr(v), 4}; }
inline auto components(const quaternion& v) noexcept {
  return std::span<const float, 4>{glm::value_ptr(v), 4};
}
/** 矩阵按列优先连续遍历，不转置。 */
template <glm::length_t C, glm::length_t R>
auto components(glm::mat<C, R, float, glm::packed_highp>& v) noexcept {
  return std::span<float, C * R>{glm::value_ptr(v), C * R};
}
template <glm::length_t C, glm::length_t R>
auto components(const glm::mat<C, R, float, glm::packed_highp>& v) noexcept {
  return std::span<const float, C * R>{glm::value_ptr(v), C * R};
}
inline auto matrix_elements(matrix4& v) noexcept {
  return std::span<float, 16>{glm::value_ptr(v), 16};
}
inline auto matrix_elements(const matrix4& v) noexcept {
  return std::span<const float, 16>{glm::value_ptr(v), 16};
}
template <class T, std::size_t N> auto components(std::array<T, N>& v) noexcept {
  return std::span<T, N>{v};
}
template <class T, std::size_t N> auto components(const std::array<T, N>& v) noexcept {
  return std::span<const T, N>{v};
}
/** 将数学分量复制到文件或 IPC 使用的固定数组，四元数保持 xyzw。 */
template <class T> auto component_array(const T& value) noexcept {
  const auto view = components(value);
  std::array<float, decltype(view)::extent> output{};
  for (std::size_t i = 0; i < output.size(); ++i)
    output[i] = view[i];
  return output;
}
static_assert(sizeof(vector3) == 3 * sizeof(float));
static_assert(sizeof(quaternion) == 4 * sizeof(float));
static_assert(sizeof(matrix4) == 16 * sizeof(float));
}

namespace gneiss {
template <> struct type_identity<math::vector3> {
  static constexpr std::string_view name() noexcept { return "vec3"; }
  static constexpr gneiss::guid guid() noexcept {
    return gneiss::guid::literal("90bcc813-a53c-4196-aa35-93f8946e82cb");
  }
};
template <> struct type_identity<math::vector2> {
  static constexpr std::string_view name() noexcept { return "vec2"; }
  static constexpr gneiss::guid guid() noexcept {
    return gneiss::guid::literal("1e1a6eaf-f385-409c-b365-d98be45f47d4");
  }
};
template <> struct type_identity<math::vector4> {
  static constexpr std::string_view name() noexcept { return "vec4"; }
  static constexpr gneiss::guid guid() noexcept {
    return gneiss::guid::literal("f4cae1c0-3da1-4fe7-ac62-a0711b4c9919");
  }
};
template <> struct type_identity<math::matrix3> {
  static constexpr std::string_view name() noexcept { return "matrix3"; }
  static constexpr gneiss::guid guid() noexcept {
    return gneiss::guid::literal("6d5184fd-12b1-468f-ab48-f6584b83436c");
  }
};
template <> struct type_identity<math::matrix4> {
  static constexpr std::string_view name() noexcept { return "matrix4"; }
  static constexpr gneiss::guid guid() noexcept {
    return gneiss::guid::literal("67dec1c6-2a38-4f05-af43-5233bdc8713c");
  }
};
template <> struct type_identity<math::quaternion> {
  static constexpr std::string_view name() noexcept { return "quaternion"; }
  static constexpr gneiss::guid guid() noexcept {
    return gneiss::guid::literal("21c111bd-d754-44f0-89c1-f7cc2775d91e");
  }
};
} // namespace gneiss
