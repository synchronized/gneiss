// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include "../../support/throws.hpp"
#include "../../support/value_result.hpp"
#include <gneiss/engine/core/base/error.hpp>
#include <gneiss/engine/core/meta/cap/object.hpp>
#include <gneiss/engine/core/meta/value_ref.hpp>
#include <gneiss/engine/core/meta/registration.hpp>
#include <gneiss/engine/core/meta/resolve.hpp>

#include <array>
#include <stdexcept>
#include <string>
#include <atomic>
#include <thread>

namespace {
gneiss::error set_object(void* target, const void* value) {
  if (*static_cast<const float*>(value) < 0) {
    return gneiss::error::invalid_argument;
  }
  if (*static_cast<const float*>(value) == 99) {
    throw std::runtime_error("对象校验异常");
  }
  *static_cast<float*>(target) = *static_cast<const float*>(value);
  return gneiss::error::success;
}
gneiss::error throwing_getter(const void* /*object*/, void* /*output*/) {
  throw std::runtime_error("test callback failure");
}
} // namespace

namespace {
bool native_values() {
  namespace reflection = gneiss;
  auto registry = gneiss::meta::create_registry();
  const gneiss::guid id{gneiss::guid::from_bytes({7})};
  const gneiss::guid native_id{gneiss::guid::from_bytes({7})};
  const std::array fields{
      gneiss::meta::property_definition{.id = gneiss::property_id{1},
                                        .type_guid = gneiss::type_identity<std::string>::guid(),
                                        .access = gneiss::meta::property_access::read_write,
                                        .name = "text"}};
  std::string text = "初始文本";
  const gneiss::meta::property_ops binding{
      .access = &gneiss::meta::detail::ops_of<std::string>(),
      .read_construct =
          [](const void* object, void* output) {
            const auto& value = *static_cast<const std::string*>(object);
            std::construct_at(static_cast<std::string*>(output), value);
            return gneiss::error::success;
          },
      .write =
          [](void* object, const void* value) {
            static_cast<std::string*>(object)->assign(*static_cast<const std::string*>(value));
            return gneiss::error::success;
          }};
  if (gneiss::meta::register_type(
          registry, {.guid = id, .schema_version = 1, .name = "sample", .properties = fields},
          {&binding, 1}) != gneiss::error::success) {
    return false;
  }
  gneiss::meta::property field;
  if ((field = gneiss::meta::resolve(registry, native_id)
                   .capability<gneiss::meta::cap::object>()
                   .find_property(gneiss::property_id{1})) ||
      !field.name().empty()) {
    return false;
  }
  gneiss::value snapshot{.payload = std::string{"旧输出"}};
  if (gneiss::meta::resolve(registry, native_id) || gneiss::meta::freeze(registry).failed())
    return false;
  auto root =
      gneiss::meta::instance::from_object(gneiss::meta::resolve(registry, native_id), &text);
  if (!root)
    return false;
  auto member = root->capability<gneiss::meta::cap::object>()->member("text");
  if (!member || gneiss::test_support::assign_value(member->read_value(), snapshot).failed())
    return false;
  if (!(field = gneiss::meta::resolve(registry, native_id)
                    .capability<gneiss::meta::cap::object>()
                    .find_property(gneiss::property_id{1})) ||
      field.name() != "text" || field.id() != gneiss::property_id{1} ||
      field.type().scalar_kind() != gneiss::value_kind::string ||
      !gneiss::meta::has_flags(field.capabilities(),
                               gneiss::meta::property_capabilities::writable) ||
      (field = gneiss::meta::resolve(registry, native_id)
                   .capability<gneiss::meta::cap::object>()
                   .find_property(gneiss::property_id{99})) ||
      !field.name().empty() ||
      (field = gneiss::meta::resolve({}, native_id)
                   .capability<gneiss::meta::cap::object>()
                   .find_property(gneiss::property_id{1})) ||
      !field.name().empty()) {
    return false;
  }
  gneiss::error foreign;
  std::thread reader([&] {
    gneiss::meta::property borrowed;
    foreign = ((borrowed = gneiss::meta::resolve(registry, native_id)
                               .capability<gneiss::meta::cap::object>()
                               .find_property(gneiss::property_id{1}))
                   ? gneiss::error::success
                   : gneiss::error::not_found);
  });
  reader.join();
  if (foreign.failed()) {
    return false;
  }
  text.assign(2000, 'x');
  auto copy = snapshot;
  if (std::get<std::string>(copy.payload) != "初始文本") {
    return false;
  }
  const gneiss::value invalid{.payload = 1.0F};
  if (member->set(invalid) != gneiss::error::invalid_argument || text.size() != 2000 ||
      member->set(copy).failed() || text != "初始文本") {
    return false;
  }
  gneiss::meta::type metadata;
  if (!(metadata = gneiss::meta::resolve(registry, native_id)) ||
      metadata.template capability<gneiss::meta::cap::object>().properties().size() != 1 ||
      metadata.template capability<gneiss::meta::cap::object>()
              .properties()[0]
              .type()
              .scalar_kind() != gneiss::value_kind::string ||
      metadata.guid() != native_id ||
      metadata.template capability<gneiss::meta::cap::object>().properties()[0].type().guid() !=
          gneiss::type_identity<std::string>::guid() ||
      gneiss::meta::resolve(registry, gneiss::guid{}) || metadata.guid() != native_id ||
      metadata.template capability<gneiss::meta::cap::object>().properties().size() != 1 ||
      gneiss::meta::resolve({}, native_id) || metadata.guid() != native_id ||
      metadata.template capability<gneiss::meta::cap::object>().properties().size() != 1) {
    return false;
  }
  auto types = gneiss::meta::registered_types(registry);
  if (types.size() != 1 || types[0].guid() != native_id ||
      !gneiss::meta::registered_types({}).empty())
    return false;
  registry.reset();
  return gneiss::test_support::assign_value(member->read_value(), snapshot) ==
             gneiss::error::success &&
         std::get<std::string>(snapshot.payload) == "初始文本";
}
} // namespace

// 旧构建入口仍允许查询其句柄。发布前后只能看到空范围或整张表。
bool concurrent_type_range() {
  namespace m = gneiss::meta;
  auto state = m::create_registry();
  if (m::registration::type<int>(state).commit().failed() ||
      m::registration::type<unsigned>(state).commit().failed())
    return false;
  std::atomic<bool> started{}, done{};
  bool valid = true;
  std::thread reader([&] {
    valid = m::registered_types(state).empty();
    started.store(true);
    do {
      const auto types = m::registered_types(state);
      valid = valid && (types.empty() || (types.size() == 2 && types.begin()->registered()));
    } while (!done.load());
    valid = valid && m::registered_types(state).size() == 2;
  });
  while (!started.load())
    std::this_thread::yield();
  const auto status = m::freeze(state);
  done.store(true);
  reader.join();
  return status.ok() && valid;
}

int main() try {
  if (!concurrent_type_range())
    return 24;
  if (!native_values()) {
    return 30;
  }
  namespace reflection = gneiss;
  // 原生对象不依赖公共句柄表；最后一个内部所有者释放后必须销毁。
  auto native = gneiss::meta::create_registry();
  if (!native) {
    return 20;
  }
  const std::weak_ptr native_lifetime = native;
  if (!gneiss::meta::registered_types(native).empty() ||
      gneiss::meta::freeze(native).failed() || !gneiss::meta::registered_types(native).empty())
    return 21;
  native.reset();
  if (!native_lifetime.expired() || gneiss::meta::freeze(native) != gneiss::error::invalid_handle) {
    return 22;
  }
  auto state = gneiss::meta::create_registry();
  const gneiss::guid type_id{gneiss::guid::from_bytes({1})};
  std::string name = "sample";
  const std::array fields{
      gneiss::meta::property_definition{
          .id = gneiss::property_id{1U},
          .type_guid = type_id,
          .access = gneiss::meta::property_access::read_write,
          .name = "value",
      },
      gneiss::meta::property_definition{.id = gneiss::property_id{2U},
                                        .type_guid = type_id,
                                        .access = gneiss::meta::property_access::read_write,
                                        .name = "candidate"},
  };
  const gneiss::meta::type_definition definition{
      .guid = type_id,
      .schema_version = 1U,
      .name = name,
      .properties = fields,
  };
  const gneiss::meta::property_ops candidate_binding{
      .access = &gneiss::meta::detail::ops_of<float>(), .read_construct = {}, .write = set_object};
  float candidate = 1;
  gneiss::value proposed = gneiss::value{};
  proposed.payload = 2.0F;
  const std::array bindings{
      gneiss::meta::property_ops{.access = &gneiss::meta::detail::ops_of<float>(),
                                 .read_construct = throwing_getter},
      candidate_binding};
  if (gneiss::meta::register_type(state, definition, bindings).failed() ||
      gneiss::meta::resolve(state, type_id))
    return 11;
  name.assign("changed");
  if (gneiss::meta::freeze(state) != gneiss::error::success) {
    return 3;
  }
  gneiss::meta::type info;
  if (!(info = gneiss::meta::resolve(state, type_id)) || info.name() != "sample" ||
      info.template capability<gneiss::meta::cap::object>().properties().size() != 2U) {
    return 4;
  }
  {
    auto root = gneiss::meta::instance::from_object(info, &candidate);
    if (!root)
      return 12;
    auto object = root->capability<gneiss::meta::cap::object>();
    auto field = object->member("candidate");
    auto readonly = root->as_const().capability<gneiss::meta::cap::object>()->member("value");
    if (!field || !readonly ||
        object->member("value")->set(gneiss::value{true}) != gneiss::error::unsupported ||
        gneiss::meta::instance::from_object(info, nullptr).error() !=
            gneiss::error::invalid_argument ||
        field->set(proposed).failed() || candidate != 2 ||
        gneiss::meta::register_type(state, definition, bindings) != gneiss::error::invalid_state)
      return 12;
    proposed.payload = -1.0F;
    if (field->set(proposed) != gneiss::error::invalid_argument || candidate != 2)
      return 13;
    proposed.payload = 99.0F;
    if (!gneiss::test_support::throws<std::runtime_error>([&] { (void)field->set(proposed); }) ||
        candidate != 2)
      return 14;
    proposed.payload = true;
    if (field->set(proposed) != gneiss::error::invalid_argument || candidate != 2)
      return 15;
    if (!gneiss::test_support::throws<std::runtime_error>([&] { (void)readonly->read_value(); }))
      return 5;
  }
  std::size_t count{};
  std::thread worker([&] { count = gneiss::meta::registered_types(state).size(); });
  worker.join();
  if (count != 1U) {
    return 6;
  }
  // 原生引用直接拥有 Registry，无公共句柄表；最后一个引用释放后销毁。
  const std::weak_ptr lifetime = state;
  auto retained = state;
  auto published = gneiss::meta::registered_types(state);
  if (published.empty())
    return 17;
  state.reset();
  if (lifetime.expired() || gneiss::meta::registered_types(retained).empty())
    return 7;
  retained.reset();
  if (lifetime.expired() || info.name() != "sample")
    return 16;
  info = {};
  if (lifetime.expired() || published.size() != 1 || published[0].name() != "sample")
    return 18;
  // 迭代器也持有注册表，范围释放后仍能读取其冻结记录。
  auto cursor = gneiss::meta::registered_types(published[0].registry()).begin();
  published = {};
  if (lifetime.expired() || cursor->guid() != type_id)
    return 19;
  auto moved = std::move(cursor);
  moved = {};
  if (lifetime.expired() || cursor->guid() != type_id)
    return 24;
  auto element = *cursor;
  cursor = {};
  if (lifetime.expired() || element.guid() != type_id)
    return 23;
  element = {};
  return lifetime.expired() ? 0 : 8;
} catch (...) {
  return 10;
}
