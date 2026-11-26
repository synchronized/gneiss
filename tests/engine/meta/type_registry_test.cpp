// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors
#include "../../support/throws.hpp"
#include "../../support/value_result.hpp"
#include <array>
#include <cstdint>
#if defined(_MSC_VER) && defined(_DEBUG) && defined(_DLL)
#include <crtdbg.h>
#endif
#include <gneiss/engine/core/math/camera.hpp>
#include <gneiss/engine/core/meta/cap/object.hpp>
#include <gneiss/engine/core/meta/value_ref.hpp>
#include <gneiss/engine/core/meta/cap/sequence.hpp>
#include <gneiss/engine/core/meta/registration.hpp>
#include <gneiss/engine/core/meta/resolve.hpp>
#include <gneiss/engine/core/serialization/builtin_registration.hpp>
#include <gneiss/engine/core/serialization/json.hpp>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>

struct reflected_object {};
struct other_object {};
struct unregistered_object {};

static_assert(sizeof(gneiss::meta::property) == sizeof(gneiss::meta::registry_ref) + sizeof(void*));

static_assert(sizeof(gneiss::meta::type) == sizeof(gneiss::meta::registry_ref) + 2 * sizeof(void*));

static_assert(std::same_as<decltype(gneiss::meta::resolve<int>()), gneiss::meta::type>);

// 默认表可能首次分配；查询可能调用自定义能力，不应提前 terminate。
static_assert(!noexcept(gneiss::meta::default_registry()));
static_assert(!noexcept(gneiss::meta::resolve<reflected_object>()));
static_assert(!noexcept(gneiss::meta::registration::type<reflected_object>()));
static_assert(noexcept(gneiss::meta::type{}.id()));
static_assert(noexcept(gneiss::meta::type{}.name()));

struct indexed_object {
  static constexpr auto type_guid = gneiss::guid::from_bytes({0x72, 1});
  std::vector<std::optional<double>> values;
  std::int16_t narrow{};
};
enum class indexed_mode { active };

static_assert(std::ranges::forward_range<gneiss::meta::type_range>);
static_assert(std::ranges::forward_range<gneiss::meta::property_range>);
static_assert(std::ranges::borrowed_range<gneiss::meta::type_range>);
static_assert(std::ranges::borrowed_range<gneiss::meta::property_range>);
static_assert(noexcept(gneiss::meta::registered_types(std::declval<const gneiss::meta::registry_ref&>())));

bool identity_indexes() {
  namespace e = gneiss;
  namespace m = e::meta;
  constexpr auto object_id = indexed_object::type_guid;
  constexpr auto enum_id = e::guid::from_bytes({0x72, 2});
  m::registry_builder builder;
  if (m::registration::native_type<const indexed_object&>(builder).failed() ||
      m::registration::native_type<indexed_object>(builder).failed() ||
      builder.contains(object_id) || builder.contains<indexed_object>())
    return false;
  // GUID 已由原生类型占用；失败不得占用另一个运行时 ID。
  auto other = m::registration::type<other_object>(builder);
  if (other.name("other").guid(object_id).commit() != e::error::invalid_argument ||
      builder.contains<other_object>() ||
      m::register_type(builder, {.guid = object_id, .schema_version = 1, .name = "dynamic"}) !=
          e::error::invalid_argument)
    return false;
  if (m::registration::type<indexed_object>(builder)
          .name("indexed")
          .property<&indexed_object::values>(e::property_id{1}, "values")
          .property<&indexed_object::narrow>(e::property_id{2}, "narrow")
          .commit()
          .failed() ||
      !builder.contains(object_id) || !builder.contains<indexed_object>() ||
      m::registration::native_type<indexed_object>(builder).failed() ||
      m::registration::native_type<indexed_mode>(builder).failed() ||
      m::registration::enumeration<indexed_mode>(builder)
          .guid(enum_id)
          .name("mode")
          .value("active", indexed_mode::active)
          .commit()
          .failed() ||
      m::registration::native_type<indexed_mode>(builder).failed() ||
      m::registration::native_type<std::int64_t>(builder).failed() ||
      m::registration::native_type<float>(builder).failed())
    return false;
  auto published = builder.freeze();
  if (!published)
    return false;
  const auto& r = *published;
  auto types = m::registered_types(r);
  if (types.size() != 2)
    return false;
  bool saw_object = false, saw_enum = false;
  for (auto type : types) {
    if (type != m::resolve(r, type.id()) || type != m::resolve(r, type.guid()))
      return false;
    saw_object |= type.guid() == object_id && type.name() == "indexed";
    saw_enum |= type.guid() == enum_id && type.is_enum();
  }
  auto only_native = m::resolve(r, e::type_identity<float>::guid());
  auto direct = m::resolve(r, e::runtime_type_of<decltype(indexed_object::values)>());
  auto narrow = m::resolve(r, e::runtime_type_of<std::int16_t>());
  return saw_object && saw_enum && only_native && !only_native.registered() &&
         only_native == m::resolve<float>(r) && direct && !direct.registered() && narrow &&
         !narrow.guid() &&
         m::resolve(r, e::type_identity<std::int64_t>::guid()).id() ==
             e::runtime_type_of<std::int64_t>() &&
         !m::resolve(r, e::guid{}) && !m::resolve(r, e::runtime_type_of<std::optional<double>>()) &&
         !m::resolve(r, e::runtime_type_of<double>()) &&
         !m::resolve(r, e::runtime_type_of<other_object>());
}

#if defined(_MSC_VER) && defined(_DEBUG) && defined(_DLL)
namespace {
// 共享调试 CRT 可拦截 Meta DLL 的真实容器分配；仅让当前线程的一次分配失败。
thread_local int allocations_left = -1;
_CRT_ALLOC_HOOK previous_hook{};
int __cdecl fail_allocation(int operation, void* data, size_t bytes, int block, long request,
                            const unsigned char* file, int line) {
  if (operation == _HOOK_ALLOC && block == _NORMAL_BLOCK && allocations_left >= 0 &&
      allocations_left-- == 0)
    return false;
  return !previous_hook || previous_hook(operation, data, bytes, block, request, file, line);
}
struct allocation_failure {
  explicit allocation_failure(int skip) {
    previous_hook = _CrtSetAllocHook(fail_allocation);
    allocations_left = skip;
  }
  ~allocation_failure() {
    allocations_left = -1;
    _CrtSetAllocHook(previous_hook);
  }
};
}

bool allocation_rollback(bool formal) {
  namespace e = gneiss;
  namespace m = e::meta;
  constexpr auto guid = indexed_object::type_guid;
  const auto id = e::runtime_type_of<indexed_object>();
  const m::type_definition def{.guid = guid, .type_id = id, .schema_version = 1, .name = "indexed"};
  auto submit = [&](m::registry_builder& builder) {
    return formal ? m::register_type(builder, def)
                  : m::registration::native_type<indexed_object>(builder);
  };
  // 类型 ID、字符串驻留和原生描述的首次初始化不属于注册表事务。
  m::registry_builder warmup;
  if (submit(warmup).failed())
    return false;
  for (int skip = 0;; ++skip) {
    m::registry_builder builder;
    try {
      allocation_failure fail(skip);
      if (submit(builder).failed())
        return false;
    } catch (const std::bad_alloc&) {
      if (builder.contains(id) || builder.contains(guid) ||
          m::registration::type<other_object>(builder).name("other").guid(guid).commit().failed())
        return false;
      auto r = builder.freeze();
      if (!r || m::resolve(*r, id) ||
          m::resolve(*r, guid).id() != e::runtime_type_of<other_object>() ||
          m::registered_types(*r).size() != 1)
        return false;
      continue;
    }
    auto r = builder.freeze();
    return skip >= 2 && r && m::resolve(*r, guid).id() == id &&
           m::resolve(*r, id).registered() == formal;
  }
}
struct freeze_base : gneiss::meta::object_type<freeze_base> {
  static constexpr std::string_view type_name = "freeze_base";
  static constexpr auto type_guid = gneiss::guid::from_bytes({0x72, 4});
  std::int16_t narrow{};
};
struct freeze_child : gneiss::meta::object_type<freeze_child, freeze_base> {
  static constexpr std::string_view type_name = "child";
  static constexpr auto type_guid = gneiss::guid::from_bytes({0x72, 3});
};

bool freeze_allocation_rollback() {
  namespace e = gneiss;
  namespace m = e::meta;
  for (int skip = 0;; ++skip) {
    m::registry_builder builder;
    if (m::registration::type<freeze_child>(builder)
            .name("child")
            .base<freeze_base>()
            .commit()
            .failed() ||
        m::registration::type<freeze_base>(builder)
            .name("freeze_base")
            .property<&freeze_base::narrow>(e::property_id{1}, "narrow")
            .commit()
            .failed())
      return false;
    m::registry_ref published;
    bool retried = false;
    try {
      allocation_failure fail(skip);
      auto result = builder.freeze();
      if (!result)
        return false;
      published = std::move(*result);
    } catch (const std::bad_alloc&) {
      if (!builder.contains<freeze_child>() || !builder.contains<freeze_base>() ||
          m::registration::type<other_object>(builder)
              .name("added_after_failure")
              .commit()
              .failed())
        return false;
      auto result = builder.freeze();
      if (!result)
        return false;
      published = std::move(*result);
      retried = true;
    }
    const auto fields = m::resolve<freeze_child>(published).capability<m::cap::object>();
    if (builder || fields.properties().size() != 1 ||
        fields.find_property("narrow").declaring_type() != m::resolve<freeze_base>(published) ||
        !m::resolve(published, e::runtime_type_of<std::int16_t>()) ||
        m::resolve<other_object>(published).registered() != retried)
      return false;
    if (!retried)
      return skip > 0;
  }
}

#endif

bool cyclic_bases() {
  namespace e = gneiss;
  namespace m = e::meta;
  m::registry_builder builder;
  // 低层定义允许由描述提供继承边；构造环时不会访问业务对象。
  auto a = e::runtime_type_of<reflected_object>();
  auto b = e::runtime_type_of<other_object>();
  auto identity = [](void* p) { return p; };
  if (m::register_type(builder, {.type_id = a,
                                 .schema_version = 1,
                                 .name = "a",
                                 .object = {.base_type = b, .upcast = identity}})
          .failed() ||
      m::register_type(builder, {.type_id = b,
                                 .schema_version = 1,
                                 .name = "b",
                                 .object = {.base_type = a, .upcast = identity}})
          .failed())
    return false;
  return builder.freeze().error() == e::error::invalid_argument && builder.contains(a) &&
         builder.contains(b) && builder.freeze().error() == e::error::invalid_argument;
}

bool typed_registration() {
  namespace e = gneiss;
  using e::error;
  auto registry = gneiss::meta::create_registry();
  const e::guid object_guid{e::guid::from_bytes({0x30})};
  const e::guid other_guid{e::guid::from_bytes({0x10})};
  const e::guid data_guid{e::guid::from_bytes({0x20})};
  const gneiss::meta::type_definition definition{
      .guid = object_guid, .schema_version = 1, .name = "Object", .properties = {}};
  gneiss::meta::type info;
  if (!(info = gneiss::meta::resolve<reflected_object>(registry)) || info.guid() != e::guid{} ||
      gneiss::meta::register_type<reflected_object>(registry, definition).failed())
    return false;
  const auto before_freeze = info;
  if (!before_freeze || before_freeze.registered() || !before_freeze.name().empty() ||
      gneiss::meta::type{} || gneiss::meta::type{}.registered())
    return false;
  auto alternate = definition;
  alternate.guid = other_guid;
  if (gneiss::meta::register_type<const reflected_object&>(registry, alternate) !=
          error::invalid_argument ||
      gneiss::meta::register_type<other_object>(registry, definition) != error::invalid_argument ||
      gneiss::meta::register_type<reflected_object>(registry, definition) !=
          error::invalid_argument ||
      gneiss::meta::register_type<void>(registry, alternate) != error::invalid_argument)
    return false;
  alternate.type_id = e::runtime_type_of<reflected_object>();
  if (gneiss::meta::register_type<other_object>(registry, alternate) != error::invalid_argument)
    return false;
  alternate.type_id = {};
  if (gneiss::meta::register_type<other_object>(registry, alternate).failed())
    return false;
  alternate.guid = data_guid;
  if (gneiss::meta::register_type(registry, alternate).failed() ||
      gneiss::meta::freeze(registry).failed())
    return false;
  if (before_freeze.registered() || !before_freeze.name().empty())
    return false;
  auto types = gneiss::meta::registered_types(registry);
  if (types.size() != 3 ||
      !(info = gneiss::meta::resolve<const reflected_object&>(registry)) || !info ||
      !info.registered() || info.guid() != object_guid ||
      !(info = gneiss::meta::resolve(registry, object_guid)) || info.name() != "Object" ||
      !(info = gneiss::meta::resolve<other_object>(registry)) || info.guid() != other_guid ||
      !(info = gneiss::meta::resolve(registry, data_guid)) || !info.registered() || info.guid() != data_guid)
    return false;
  if (gneiss::meta::resolve(registry, e::type_id{}) || info.guid() != data_guid ||
      !(info = gneiss::meta::resolve<unregistered_object>(registry)) ||
      info.id() != e::runtime_type_of<unregistered_object>() || info.registered() || info.guid() ||
      gneiss::meta::register_type<reflected_object>(registry, definition) != error::invalid_state)
    return false;
  std::array<bool, 4> queried{};
  std::array<std::thread, 4> readers;
  for (std::size_t i = 0; i < readers.size(); ++i) {
    readers[i] = std::thread([&, i] {
      gneiss::meta::type metadata;
      queried[i] = (metadata = gneiss::meta::resolve<reflected_object>(registry)) &&
                   metadata.guid() == object_guid;
    });
  }
  for (auto& reader : readers)
    reader.join();
  for (bool success : queried)
    if (!success)
      return false;
  registry.reset();
  return (info = gneiss::meta::resolve<reflected_object>(registry)) && !info.registered() &&
         info.id() == e::runtime_type_of<reflected_object>();
}

bool math_registration() {
  namespace e = gneiss;
  namespace m = e::meta;
  auto registry = m::create_registry();
  if (!registry || gneiss::serialization::register_builtin_types(registry).failed() ||
      m::freeze(registry).failed())
    return false;
  auto transform = m::resolve<e::math::transform>(registry);
  auto camera = m::resolve<e::math::camera_settings>(registry);
  if (!transform || !camera ||
      transform.template capability<gneiss::meta::cap::object>().properties().size() != 3 ||
      camera.template capability<gneiss::meta::cap::object>().properties().size() != 3)
    return false;
  e::serialization::write_context context{registry};
  e::serialization::read_context read_context{registry};
  e::math::camera_settings settings{1.0F, 0.1F, 100.0F};
  auto encoded = e::serialization::json::encode_bytes(context, settings);
  if (!encoded)
    return false;
  auto decoded = e::serialization::json::decode<e::math::camera_settings>(read_context, *encoded);
  if (!decoded || decoded->fov != settings.fov || decoded->near_plane != settings.near_plane ||
      decoded->far_plane != settings.far_plane)
    return false;
  const std::string invalid = R"({"fov":1,"near":10,"far":1})";
  auto unchecked = e::serialization::json::decode<e::math::camera_settings>(
      read_context, std::as_bytes(std::span{invalid.data(), invalid.size()}));
  e::math::transform value;
  auto status = gneiss::meta::instance::from_object(
                    gneiss::meta::resolve(registry, e::math::transform::type_guid), &value)
                    ->capability<gneiss::meta::cap::object>()
                    ->member(gneiss::property_id{3})
                    ->set(e::value{e::math::vector3{0, 1, 1}});
  // 通用解码只恢复字段；相机采用边界显式检查透视范围。
  return unchecked && !unchecked->valid() && status == e::error::invalid_argument &&
         value.scale.x == 1;
}
bool frozen_lookup() {
  namespace e = gneiss;
  namespace m = e::meta;
  auto registry = m::create_registry();
  if (!registry)
    return false;
  constexpr auto id = e::guid::literal("ae3d9e6b-f246-4f8e-bb9d-5b6c38e1d402");
  std::vector<std::string> names;
  std::vector<m::property_definition> fields;
  names.reserve(128);
  fields.reserve(128);
  // 注册顺序、ID 顺序与名称顺序各不相同。
  for (std::uint32_t i = 0; i < 128; ++i) {
    names.push_back("field_" + std::to_string(i));
    fields.push_back(
        {gneiss::property_id{(127 - i) * 3 + 1}, id, m::property_access::read_write, names.back()});
  }
  if (m::register_type(registry,
                       {.guid = id, .schema_version = 1, .name = "indexed", .properties = fields})
          .failed() ||
      gneiss::meta::resolve(registry, id)
          .capability<gneiss::meta::cap::object>()
          .find_property(gneiss::property_id{1}) ||
      m::freeze(registry).failed() || m::freeze(registry).failed())
    return false;
  auto type = m::resolve(registry, id);
  if (!type)
    return false;
  for (const auto& field : fields) {
    auto by_id = type.template capability<gneiss::meta::cap::object>().find_property(field.id);
    auto by_name = type.template capability<gneiss::meta::cap::object>().find_property(field.name);
    if (!by_id || !by_name || by_id.name() != field.name || by_name.id() != field.id)
      return false;
  }
  return !type.template capability<gneiss::meta::cap::object>().find_property(
             gneiss::property_id{2}) &&
         !type.template capability<gneiss::meta::cap::object>().find_property(
             gneiss::property_id{999}) &&
         !type.template capability<gneiss::meta::cap::object>().find_property("") &&
         !type.template capability<gneiss::meta::cap::object>().find_property("field_128");
}
// 冻结时扩展能力查询抛异常，不能伪装为普通注册错误；临时状态不发布。
bool freeze_exception_contract() {
  namespace e = gneiss;
  namespace m = e::meta;
  m::registry_builder builder;
  static bool fail = true;
  static const m::cap::binding<m::cap::sequence> sequence{
      {.element = []() -> const m::type_ops& {
         if (fail)
           throw std::runtime_error{"type capability"};
         return m::detail::ops_of<float>();
       },
       .size = [](const void*) -> std::size_t { return 0; },
       .const_at = [](const void*, std::size_t) -> const void* { return nullptr; }}};
  static const m::type_ops access{.id = e::runtime_type_of<std::vector<float>>(),
                                  .category = &sequence};
  const m::property_definition field{.id = gneiss::property_id{1}, .name = "values"};
  const m::type_definition definition{.guid = e::guid::from_bytes({0x79}),
                                      .schema_version = 1,
                                      .name = "freeze_failure",
                                      .properties = {&field, 1}};
  const m::property_ops binding{.access = &access,
                                .const_borrow = [](const void* p) { return p; }};
  if (m::register_type(builder, definition, {&binding, 1}).failed())
    return false;
  if (!gneiss::test_support::throws<std::runtime_error>([&] { (void)builder.freeze(); }))
    return false;
  if (!builder.contains(definition.guid))
    return false;
  fail = false;
  auto published = builder.freeze();
  if (!published || builder.valid())
    return false;
  const auto& registry = *published;
  fail = true;
  // 查询自定义元素能力时抛异常不能变成“未找到”，也不能在视图 noexcept 内终止。
  auto property = m::resolve(registry, definition.guid)
                      .template capability<gneiss::meta::cap::object>()
                      .find_property(field.id);
  if (!property || !gneiss::test_support::throws<std::runtime_error>([&] {
        (void)property.type().capability<m::cap::sequence>().element_type();
      }) ||
      m::resolve(registry, e::runtime_type_of<unregistered_object>()))
    return false;
  fail = false;
  return property.type().capability<m::cap::sequence>().element_type() &&
         !m::resolve(registry, e::runtime_type_of<unregistered_object>());
}
#if defined(GNEISS_IDENTITY_TEST_MODULE)
#ifdef _WIN32
__declspec(dllimport)
#endif
gneiss::meta::registry_ref module_default_registry();
#endif
int main() {
#if defined(_MSC_VER) && defined(_DEBUG) && defined(_DLL)
  if (!allocation_rollback(false) || !allocation_rollback(true) || !freeze_allocation_rollback())
    return 35;
#endif
  if (!cyclic_bases())
    return 36;
  if (!identity_indexes())
    return 34;
#if defined(GNEISS_IDENTITY_TEST_MODULE)
  if (module_default_registry() != gneiss::meta::default_registry())
    return 99;
#endif
  if (!freeze_exception_contract())
    return 33;
  if (!frozen_lookup())
    return 32;
  if (!math_registration())
    return 30;
  auto empty = gneiss::meta::create_registry();
  if (!empty)
    return 30;
  auto unfrozen = gneiss::meta::is_frozen(empty);
  auto unavailable = gneiss::meta::registered_types(empty);
  if (unfrozen || !unavailable.empty())
    return 31;

  if (!typed_registration())
    return 20;

  using gneiss::error;
  constexpr gneiss::guid object_type{gneiss::guid::from_bytes({0x20})};
  constexpr gneiss::guid scalar_type{gneiss::guid::from_bytes({0x10})};
  const gneiss::meta::property_definition field{gneiss::property_id{1}, scalar_type,
                                                gneiss::meta::property_access::read_write, "value"};
  const std::array duplicate_fields{field, field};
  gneiss::meta::type_definition object{object_type, {}, 1, "Object", {&field, 1}};
  gneiss::meta::type_definition scalar{scalar_type, {}, 1, "Scalar", {}};
  auto registry = gneiss::meta::create_registry();
  std::int64_t stored = 2;
  const gneiss::meta::property_ops binding{
      .access = &gneiss::meta::detail::ops_of<std::int64_t>(),
      .read_construct = [](const void* object, void* output) -> error {
        std::construct_at(static_cast<std::int64_t*>(output),
                          *static_cast<const std::int64_t*>(object));
        return error::success;
      },
      .write = [](void* object, const void* value) -> error {
        const auto next = *static_cast<const std::int64_t*>(value);
        if (next < -10 || next > 10)
          return error::invalid_argument;
        *static_cast<std::int64_t*>(object) = next;
        return error::success;
      }};

  if (gneiss::meta::is_frozen(registry) ||
      !gneiss::meta::registered_types(registry).empty() ||
      gneiss::meta::register_type(registry, scalar).failed() ||
      gneiss::meta::register_type(registry, object, {&binding, 1}).failed())
    return 1;
  auto invalid = object;
  invalid.properties = duplicate_fields;
  if (gneiss::meta::register_type(registry, invalid) != error::invalid_argument)
    return 2;
  invalid = object;
  invalid.schema_version = 2;
  if (gneiss::meta::register_type(registry, invalid) != error::invalid_argument)
    return 3;
  invalid = scalar;
  invalid.name = "\xC0\xAF";
  if (gneiss::meta::register_type(registry, invalid) != error::invalid_argument)
    return 4;
  invalid.guid = {};
  invalid.name = "nil";
  if (gneiss::meta::register_type(registry, invalid) != error::invalid_argument)
    return 5;
  if (gneiss::meta::register_type(registry, object, {&binding, 1}) != error::invalid_argument ||
      gneiss::meta::freeze(registry).failed() || gneiss::meta::freeze(registry).failed() ||
      !gneiss::meta::is_frozen(registry) ||
      gneiss::meta::register_type(registry, object) != error::invalid_state ||
      gneiss::meta::registered_types(registry).size() != 2)
    return 6;
  gneiss::meta::type info;
  gneiss::meta::property metadata;
  if (!(info = gneiss::meta::resolve(registry, scalar_type)) || info.guid() != scalar_type ||
      !(info = gneiss::meta::resolve(registry, object_type)) || info.name() != "Object" ||
      info.schema_version() != 1 ||
      info.template capability<gneiss::meta::cap::object>().properties().size() != 1 ||
      !(metadata = gneiss::meta::resolve(registry, object_type)
                       .capability<gneiss::meta::cap::object>()
                       .find_property(gneiss::property_id{1})) ||
      metadata.name() != "value" ||
      gneiss::meta::resolve(registry, object_type)
          .capability<gneiss::meta::cap::object>()
          .find_property(gneiss::property_id{2}))
    return 7;
  {
    auto root = gneiss::meta::instance::from_object(info, &stored);
    auto bound_field = root->capability<gneiss::meta::cap::object>()->member("value");
    if (!bound_field)
      return 8;
    gneiss::value value;
    if (gneiss::test_support::assign_value(bound_field->read_value(), value).failed() ||
        std::get<std::int64_t>(value.payload) != 2)
      return 8;
    value.payload = std::int64_t{7};
    if (bound_field->set(value).failed() || stored != 7)
      return 9;
    value.payload = std::int64_t{11};
    if (bound_field->set(value) != error::invalid_argument || stored != 7)
      return 10;
  }
  {
    namespace m = gneiss::meta;
    m::registry_builder other;
    if (m::register_type(other, scalar).failed() ||
        m::register_type(other, object, {&binding, 1}).failed())
      return 37;
    auto published = other.freeze();
    if (!published || !m::resolve(*published, object_type))
      return 38;
    auto root = m::instance::from_object(info, &stored);
    if (!root || m::resolve(registry, info) != info || m::resolve(*published, info) ||
        m::resolve({}, info))
      return 39;
    auto same = m::view(registry, *root);
    if (!same || same->data() != &stored || same->type() != info ||
        m::view(*published, *root).error() != error::invalid_argument ||
        m::view({}, root->as_const()).error() != error::invalid_argument)
      return 40;
  }
  const std::weak_ptr lifetime = registry;
  registry.reset();
  if (lifetime.expired() || metadata.name() != "value")
    return 12;
  metadata = {};
  info = {};
  return lifetime.expired() &&
                 gneiss::meta::registered_types(registry).empty()
             ? 0
             : 11;
}
