// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors
#include <gneiss/engine/core/meta/instance.hpp>

// 只传递类型和借用句柄时，原生模型表和具体视图应保持不完整。
namespace header_boundary {
template <class T> concept complete = requires { sizeof(T); };
static_assert(!complete<gneiss::meta::type_ops>);
static_assert(!complete<gneiss::meta::cap::basic_sequence_view<gneiss::meta::access_mode::read_only>>);
}

#include <gneiss/engine/core/meta/view.hpp>

// 原生装配能生成 vector 模型，类型访问外观仍只需前置声明。
static_assert(gneiss::meta::cap::sequence_traits<std::vector<int>>::enabled);
static_assert(!header_boundary::complete<gneiss::meta::cap::sequence_facade>);

#include <gneiss/engine/core/meta/cap/representation.hpp>
#include <gneiss/engine/core/meta/cap/sequence.hpp>
#include <gneiss/engine/core/meta/cap/sequence/model.hpp>
#include <gneiss/engine/core/meta/cap/enumeration.hpp>
#include <gneiss/engine/core/meta/cap/object.hpp>
#include <gneiss/engine/core/meta/cap/variant.hpp>
#include <gneiss/engine/core/meta/cap/variant/model.hpp>
#include <gneiss/engine/core/meta/cap/reference.hpp>
#include <gneiss/engine/core/meta/cap/optional.hpp>
#include <gneiss/engine/core/meta/cap/associative.hpp>
#include <gneiss/engine/core/meta/cap/associative/model.hpp>

#include "../../support/throws.hpp"
#include "capability_fixture.hpp"
#include <cstdio>
#include <gneiss/engine/core/meta/registration.hpp>
#include <gneiss/engine/core/meta/resolve.hpp>
#include <gneiss/engine/core/meta/value_ref.hpp>
#include <gneiss/engine/core/serialization/json.hpp>
#include <gneiss/engine/core/serialization/policy.hpp>
#include <gneiss/engine/core/serialization/reference_snapshot.hpp>
#include <stdexcept>

namespace e = gneiss;
namespace m = e::meta;
template <m::cap::contract C> auto query(m::type type) { return type.capability<C>(); }
template <class C>
concept builtin_contract =
    m::cap::contract<C> && !m::cap::extension_contract<C> &&
    std::derived_from<typename C::facade_type, m::cap::type_capability_base<C>> &&
    std::same_as<decltype(query<C>({})), typename C::facade_type>;
static_assert(builtin_contract<m::cap::associative>);
static_assert(builtin_contract<m::cap::optional>);
static_assert(builtin_contract<m::cap::reference>);
static_assert(builtin_contract<m::cap::variant>);
static_assert(builtin_contract<m::cap::object>);
static_assert(builtin_contract<m::cap::enumeration>);
static_assert(builtin_contract<m::cap::sequence>);
static_assert(builtin_contract<m::cap::representation>);
static_assert(std::same_as<decltype(query<e::serialization::cap::reference_snapshot>({})),
                           e::serialization::cap::reference_snapshot_facade>);
#define CHECK(expression)                                                                          \
  do {                                                                                             \
    if (!(expression)) {                                                                           \
      std::fprintf(stderr, "line %d: %s\n", __LINE__, #expression);                                \
      return 1;                                                                                    \
    }                                                                                              \
  } while (false)

struct projected_sequence {
  std::array<int, 2> values{4, 7};
};
namespace gneiss::meta {
template <> struct cap::sequence_traits<projected_sequence> {
  using value_type = projected_sequence;
  using element = int;
  static constexpr bool enabled = true;
  static std::size_t size(const projected_sequence& s) { return s.values.size(); }
  static const int* at(const projected_sequence& s, std::size_t i) { return &s.values[i]; }
};
struct projected_tail : cap::sequence_traits<projected_sequence> {
  using value_type = projected_sequence;
  static std::size_t size(const value_type&) { return 1; }
  static const int* at(const value_type& s, std::size_t) { return &s.values.back(); }
  static error set(value_type& s, std::size_t, int value) {
    if (value < 0)
      return error::invalid_argument;
    s.values.back() = value;
    return error::success;
  }
};
template <> struct cap::static_capability_traits<projected_sequence> {
  using type = cap::capability_list<cap::capability_binding<cap::sequence, projected_tail>>;
};
}
struct numbers {
  std::vector<float> values{1, 2};
  bool fail_resize = false;
  bool fail_length = false;
};
struct readonly_numbers {
  std::array<float, 2> values{3, 4};
};
template <bool Mutable> struct dictionary {
  std::map<std::string, float> values{{"z", 2.0F}, {"a", 1.0F}};
};

struct mapped_value {
  static constexpr std::string_view type_name = "mapped_value";
  static constexpr e::guid type_guid = e::guid::literal("bcf96129-a1c2-4623-93e8-7bf1a2a32e1f");
  std::int64_t number = 7;
};

struct mapped_owner {
  static constexpr std::string_view type_name = "mapped_owner";
  static constexpr e::guid type_guid = e::guid::literal("e87d2ec8-fad3-4c0a-984f-9b7a2737f378");
  mapped_value stored;
  const mapped_value& get() const { return stored; }
  e::error set(const mapped_value& candidate) {
    if (candidate.number < 0)
      return e::error::invalid_argument;
    stored = candidate;
    return e::error::success;
  }
};

namespace gneiss::meta {
template <> struct value_traits<mapped_value> {
  static constexpr bool enabled = true;
  static value read(const mapped_value& input) { return value{std::int64_t{input.number}}; }
  static error write(mapped_value& target, const value& input) {
    const auto* decoded = std::get_if<std::int64_t>(&input.payload);
    if (!decoded)
      return error::invalid_argument;
    target.number = *decoded;
    return error::success;
  }
};

template <> struct cap::sequence_traits<numbers> {
  using value_type = numbers;
  static constexpr bool enabled = true;
  using element = float;
  static std::size_t size(const numbers& v) { return v.values.size(); }
  static const float* at(const numbers& v, std::size_t i) { return &v.values[i]; }
  static float* at(numbers& v, std::size_t i) { return &v.values[i]; }
  static void resize(numbers& v, std::size_t n) {
    if (v.fail_resize)
      throw std::bad_alloc{};
    if (v.fail_length)
      throw std::length_error{"element construction"};
    v.values.resize(n);
  }
};
template <> struct cap::sequence_traits<readonly_numbers> {
  using value_type = readonly_numbers;
  static constexpr bool enabled = true;
  using element = float;
  static std::size_t size(const readonly_numbers& v) { return v.values.size(); }
  static const float* at(const readonly_numbers& v, std::size_t i) { return &v.values[i]; }
};
template <bool Mutable> struct cap::associative_traits<dictionary<Mutable>> {
  using value_type = dictionary<Mutable>;
  static constexpr bool enabled = true;
  using element = float;
  static std::size_t size(const dictionary<Mutable>& v) { return v.values.size(); }
  static std::vector<std::string> keys(const dictionary<Mutable>&) { return {"z", "a"}; }
  static const float* find(const dictionary<Mutable>& v, std::string_view k) {
    auto it = v.values.find(std::string(k));
    return it == v.values.end() ? nullptr : &it->second;
  }
  static float* find(dictionary<Mutable>& v, std::string_view k)
    requires Mutable
  {
    auto it = v.values.find(std::string(k));
    return it == v.values.end() ? nullptr : &it->second;
  }
  static float* insert(dictionary<Mutable>& v, std::string_view k)
    requires Mutable
  {
    return &v.values.try_emplace(std::string(k)).first->second;
  }
  static bool erase(dictionary<Mutable>& v, std::string_view k)
    requires Mutable
  {
    return v.values.erase(std::string(k)) != 0;
  }
  static void clear(dictionary<Mutable>& v)
    requires Mutable
  {
    v.values.clear();
  }
};
}

struct represented_value {
  explicit represented_value(std::int64_t input) : number(input) {}
  std::int64_t number;
};
namespace gneiss::meta {
struct represented_traits {
  using value_type = represented_value;
  static constexpr bool enabled = true;
  using representation_type = std::int64_t;
  static result<representation_type> encode(const represented_value& source) {
    return source.number;
  }
  static result<represented_value> decode(const representation_type& source) {
    return represented_value{source};
  }
};
template <> struct cap::static_capability_traits<represented_value> {
  using type =
      cap::capability_list<cap::capability_binding<cap::representation, represented_traits>>;
};
}

struct document {
  static constexpr std::string_view type_name = "ops_document";
  static constexpr e::guid type_guid = e::guid::from_bytes({96, 21});
  numbers sequence;
  dictionary<true> mapping;
};
struct non_default {
  static constexpr std::string_view type_name = "ops_non_default";
  static constexpr e::guid type_guid = e::guid::from_bytes({96, 22});
  explicit non_default(float v) : number(v) {}
  float number;
};

struct throwing_value {
  static constexpr std::string_view type_name = "ops_throwing_value";
  static constexpr e::guid type_guid = e::guid::from_bytes({96, 23});
  throwing_value() = default;
  throwing_value(throwing_value&&) { throw 1; }
  throwing_value& operator=(throwing_value&&) = default;
};
using throwing_choice = std::variant<int, throwing_value>;
using choice = std::variant<std::int32_t, std::string>;
using reordered_choice = std::variant<std::string, std::int32_t>;
namespace gneiss::meta {
template <> struct cap::variant_case_traits<throwing_choice> {
  static constexpr std::array<std::string_view, 2> names{"number", "throwing"};
};
template <> struct cap::variant_case_traits<choice> {
  static constexpr std::array<std::string_view, 2> names{"number", "text"};
};
template <> struct cap::variant_case_traits<reordered_choice> {
  static constexpr std::array<std::string_view, 2> names{"text", "number"};
};
}

struct variant_document {
  static constexpr std::string_view type_name = "ops_variant_document";
  static constexpr e::guid type_guid = e::guid::from_bytes({96, 24});
  std::vector<choice> entries;
  std::optional<choice> selected;
};

namespace {
using capability_test::capability_subject;
using capability_test::probe_contract;
struct capability_property_owner {
  capability_subject subject{7};
  capability_subject get() const { return subject; }
  e::error set(const capability_subject& candidate) {
    if (candidate.value < 0)
      return e::error::invalid_argument;
    subject = candidate;
    return e::error::success;
  }
};
}

template <class Instance, class C>
concept can_query_instance_capability =
    requires(const Instance& target) { target.template capability<C>(); };
static_assert(!can_query_instance_capability<m::instance, probe_contract<4>>);

template <class V>
concept can_set_probe = requires(const V& view) { view.set(1); };
using writable_probe = probe_contract<1>::view_type<m::access_mode::read_write>;
using readonly_probe_type = probe_contract<1>::view_type<m::access_mode::read_only>;
static_assert(can_set_probe<writable_probe> && !can_set_probe<readonly_probe_type>);
static_assert(
    std::same_as<decltype(std::declval<writable_probe>().as_const()), readonly_probe_type>);
static_assert(!std::constructible_from<writable_probe, readonly_probe_type>);
static_assert(std::same_as<m::access_pointer_t<const int, m::access_mode::read_write>, const int*>);

static int cross_module_capabilities() {
  capability_test::subject_sequence values(2);
  auto local = m::view(m::registry_ref{}, values);
  auto remote = capability_test::sequence_type_from_module();
  const auto resolved = m::resolve<capability_test::subject_sequence>({});
  CHECK(!remote.registered() && remote == resolved);
  CHECK(resolved.capability<probe_contract<1>>() && local.type().capability<probe_contract<2>>());
  auto empty = remote.capability<probe_contract<1>>().bind(local);
  auto multiple = remote.capability<probe_contract<2>>().bind(local);
  CHECK(empty && multiple);
  auto readonly = multiple->as_const();
  const auto empty_before = empty->get();
  const auto multiple_before = readonly.get();
  CHECK(empty_before && *empty_before == 0 && multiple_before && *multiple_before == 1);
  CHECK(multiple->set(0) == e::error::unsupported);
  auto sequence = query<m::cap::sequence>(remote).bind(local);
  CHECK(sequence && sequence->size() == 2 && sequence->resize(0).ok());
  const auto empty_after = empty->get();
  const auto multiple_after = readonly.get();
  CHECK(empty_after && *empty_after == 1 && multiple_after && *multiple_after == 0);
  return 0;
}

static int configured_binding_lifetime() {
  using contract = probe_contract<5, std::shared_ptr<const int>>;
  capability_subject object{19};
  std::weak_ptr<const int> config_lifetime;
  std::weak_ptr<m::type_registry_state> registry_lifetime;
  std::optional<contract::view_type<m::access_mode::read_only>> readonly;
  {
    auto registry = m::create_registry();
    registry_lifetime = registry;
    auto settings = std::make_shared<const int>(31);
    config_lifetime = settings;
    CHECK((m::registration::type<capability_subject>(registry)
               .name("capability_subject")
               .guid(capability_subject::type_guid)
               .capability<contract, capability_test::probe_model<5>>(settings)
               .commit())
              .ok());
    CHECK(m::freeze(registry).ok());
    CHECK((m::registration::type<capability_subject>(registry)
               .name("capability_subject")
               .guid(capability_subject::type_guid)
               .capability<contract, capability_test::probe_model<5>>(settings)
               .commit()) == e::error::invalid_state);
    settings.reset();
    auto facade = m::resolve<capability_subject>(registry).capability<contract>();
    auto view = facade.bind(m::view(registry, object));
    CHECK(view);
    auto copy = facade;
    auto retained = std::move(copy);
    registry.reset();
    CHECK(retained && *retained.binding->data == 31);
    auto view_copy = *view;
    auto retained_view = std::move(view_copy);
    readonly.emplace(retained_view.as_const());
  }
  CHECK(!config_lifetime.expired() && !registry_lifetime.expired());
  auto value = readonly->get();
  CHECK(value && *value == 19 && *readonly->configuration() == 31);
  readonly.reset();
  CHECK(config_lifetime.expired() && registry_lifetime.expired());
  return 0;
}

template <class T>
concept can_view_in_registry =
    requires(m::registry_ref r, T&& value) { m::view(r, std::forward<T>(value)); };
static_assert(!can_view_in_registry<int> && !can_view_in_registry<const int>);
static_assert(!can_view_in_registry<volatile int&> && can_view_in_registry<const int&>);
static_assert(can_view_in_registry<m::instance> && can_view_in_registry<const m::const_instance&>);
static_assert(std::same_as<decltype(m::view(std::declval<m::registry_ref>(),
                                            std::declval<const m::instance&>())),
                           e::result<m::instance>>);

static int registry_reassociation(const m::registry_ref& configured,
                                  const m::registry_ref& separate) {
  capability_subject object;
  const auto original = m::view(configured, object);
  auto rebound = m::view(separate, original);
  CHECK(rebound && rebound->data() == original.data() && rebound->registry() == separate);
  auto new_probe = rebound->capability<probe_contract<3>>();
  CHECK(new_probe && new_probe->configuration() == 29 && new_probe->set(23).ok() &&
        object.value == 23);
  CHECK(original.registry() == configured &&
        original.capability<probe_contract<3>>()->configuration() == 17);
  auto encoded = e::serialization::json::encode_instance(rebound->as_const());
  CHECK(encoded);
  auto copy = e::serialization::json::decode<capability_subject>(
      e::serialization::read_context{separate}, *encoded);
  CHECK(copy && copy->value == object.value);
  auto readonly = m::view({}, rebound->as_const());
  static_assert(std::same_as<decltype(readonly), e::result<m::const_instance>>);
  CHECK(readonly && readonly->try_cast<capability_subject>() == &object && !readonly->registry());
  CHECK(!readonly->type().registered() && !readonly->type().capability<probe_contract<3>>());
  CHECK(m::resolve(configured, readonly->type()) == m::resolve<capability_subject>(configured));
  CHECK(m::view(separate, m::instance{}).error() == e::error::invalid_state);
  CHECK(!m::resolve(configured, m::type{}));

  auto sequence_type =
      m::resolve(separate, m::resolve<std::vector<capability_subject>>(configured));
  CHECK(!sequence_type.registered() && sequence_type.registry() == separate);
  auto element_type = sequence_type.capability<m::cap::sequence>().element_type();
  CHECK(element_type == m::resolve<capability_subject>(separate));
  CHECK(element_type.capability<probe_contract<3>>().binding->data == 29);
  auto variant_type =
      m::resolve(separate, m::resolve<std::variant<int, capability_subject>>(configured));
  auto branch = variant_type.capability<m::cap::variant>().alternative(1);
  CHECK(branch && *branch == element_type);
  return 0;
}

int main() {
  static_assert(!std::is_copy_constructible_v<m::registry_builder>);
  static_assert(std::is_nothrow_move_constructible_v<m::registry_builder>);
  m::registry_builder initial;
  auto extension = m::registration::extend_type<capability_subject>(initial);
  extension.capability<probe_contract<3>>(7);
  CHECK(extension.commit() == e::error::not_found);
  m::registry_builder builder = std::move(initial);
  CHECK(!initial && initial.freeze().error() == e::error::invalid_state);
  CHECK(!builder.contains<capability_subject>());
  CHECK((m::registration::type<capability_property_owner>(builder)
             .name("capability_property_owner")
             .property<&capability_property_owner::get, &capability_property_owner::set>(
                 e::property_id{1}, "subject")
             .commit()
             .ok()));
  CHECK(builder.freeze().error() == e::error::not_found && builder.valid());
  CHECK(m::registration::type<capability_subject>(builder)
            .name("capability_subject")
            .guid(capability_subject::type_guid)
            .property<&capability_subject::value>(e::property_id{1}, "value")
            .commit()
            .ok());
  CHECK(builder.contains<capability_subject>() && builder.contains(capability_subject::type_guid));
  CHECK(extension.commit().ok() && extension.commit() == e::error::invalid_state);
  auto conflicting = m::registration::extend_type<capability_subject>(builder);
  CHECK(conflicting.capability<probe_contract<5>>(9).capability<probe_contract<3>>(8).commit() ==
        e::error::invalid_argument);
  CHECK(conflicting.commit() == e::error::invalid_argument);
  CHECK(m::registration::extend_type<capability_subject>(builder)
            .capability<probe_contract<1>>()
            .commit() == e::error::invalid_argument);
  CHECK(m::registration::extend_type<capability_subject>(builder)
            .capability<probe_contract<6>>(probe_contract<6>::ops_type{}, 10)
            .commit() == e::error::invalid_argument);
  CHECK(m::registration::extend_type<capability_subject>(builder)
            .capability<probe_contract<6>>(capability_test::probe_model<6>::ops, 10)
            .commit()
            .ok());
  auto pending = m::registration::type<int>(builder);
  auto published = builder.freeze();
  CHECK(published && !builder && builder.freeze().error() == e::error::invalid_state);
  CHECK(pending.commit() == e::error::invalid_state);
  auto orphan = [] {
    m::registry_builder owner;
    return m::registration::type<int>(owner);
  }();
  CHECK(orphan.commit() == e::error::invalid_state);
  m::registry_builder replaced;
  auto detached = m::registration::type<int>(replaced);
  replaced = m::registry_builder{};
  CHECK(detached.commit() == e::error::invalid_state && replaced.freeze());
  const auto& plugins = *published;
  const auto fields =
      m::resolve<capability_subject>(plugins).capability<m::cap::object>().properties();
  CHECK(fields.size() == 1 && (*fields.begin()).name() == "value");
  auto json = e::serialization::json::encode(e::serialization::write_context{plugins},
                                             capability_subject{42});
  CHECK(json && json->find("value") != std::string::npos);
  auto copy = e::serialization::json::decode<capability_subject>(
      e::serialization::read_context{plugins}, *json);
  CHECK(copy && copy->value == 42);
  auto plugin_type = m::resolve<capability_subject>(plugins);
  CHECK(plugin_type.capability<probe_contract<3>>().binding->data == 7);
  CHECK(plugin_type.capability<probe_contract<6>>().binding->data == 10);
  CHECK(!plugin_type.capability<probe_contract<5>>());
  CHECK(m::registration::extend_type<capability_subject>(builder)
            .capability<probe_contract<5>>()
            .commit() == e::error::invalid_state);
  CHECK(configured_binding_lifetime() == 0);
  auto native = m::resolve<capability_subject>({});
  CHECK(native.capability<probe_contract<1>>().binding->data == 1);
  CHECK(native.capability<probe_contract<2>>().binding->data == 2);
  CHECK(!native.capability<probe_contract<3>>().binding);
  CHECK(native.capability<probe_contract<4>>().binding->data == 4);
  CHECK(cross_module_capabilities() == 0);
  std::vector<int> plain{2, 3};
  const auto native_vector = m::view(m::registry_ref{}, plain);
  auto plain_view = query<m::cap::sequence>(native_vector.type()).bind(native_vector);
  CHECK(plain_view && plain_view->size() == 2 && !native_vector.type().registered());
  CHECK(!m::detail::ops_of<std::vector<int>>().query_static_capability);
  projected_sequence projected;
  auto tail = m::view(std::as_const(projected)).as_sequence();
  CHECK(tail && tail->size() == 1 && *tail->at(0)->try_cast<int>() == 7);
  CHECK(!m::detail::ops_of<projected_sequence>().query_static_capability);
  auto element = m::view(projected).as_sequence()->element(0);
  CHECK(element && !element->borrowable() && element->const_borrowable());
  CHECK(element->set(-1) == e::error::invalid_argument && projected.values.back() == 7);
  CHECK(element->set(11).ok() && projected.values.back() == 11);

  auto configured = m::create_registry();
  constexpr auto subject_guid = capability_subject::type_guid;
  CHECK((m::registration::type<capability_subject>(configured)
             .name("capability_subject")
             .guid(subject_guid)
             .capability<probe_contract<3>>(17)
             .property<&capability_subject::value>(e::property_id{1}, "local_value")
             .commit())
            .ok());
  CHECK((m::registration::type<capability_property_owner>(configured)
             .name("capability_property_owner")
             .guid(e::guid::from_bytes({130, 2}))
             .property<&capability_property_owner::get, &capability_property_owner::set>(
                 e::property_id{1}, "subject")
             .commit())
            .ok());
  CHECK(m::freeze(configured).ok());
  const auto registered = m::resolve(configured, subject_guid);
  CHECK(registered.capability<probe_contract<1>>().binding->data == 1);
  CHECK(registered.capability<probe_contract<3>>().binding->data == 17);
  capability_subject object;
  auto bound = m::view(configured, object).capability<probe_contract<3>>();
  CHECK(bound && bound->configuration() == 17);
  CHECK(bound->set(12).ok() && object.value == 12);
  auto readonly_probe =
      registered.capability<probe_contract<3>>().bind(m::view(configured, std::as_const(object)));
  CHECK(readonly_probe && readonly_probe->configuration() == 17);
  auto read_direct = readonly_probe->get();
  CHECK(read_direct && *read_direct == 12);

  capability_property_owner proxy_owner;
  auto proxy_owner_view = m::view(configured, proxy_owner).capability<m::cap::object>();
  CHECK(proxy_owner_view);
  auto property = proxy_owner_view->member("subject");
  CHECK(property);
  CHECK(!property->try_borrow().type());
  auto candidate = property->get();
  CHECK(candidate && candidate->owns_value());
  auto proxy = candidate->try_borrow().capability<probe_contract<3>>();
  CHECK(proxy);
  auto read_proxy = proxy->get();
  CHECK(read_proxy && *read_proxy == 7);
  CHECK(proxy->set(14).ok() && proxy_owner.subject.value == 7);
  CHECK(property->set(candidate->try_borrow_const()).ok() && proxy_owner.subject.value == 14);
  CHECK(proxy->set(-1).ok());
  CHECK(property->set(candidate->try_borrow_const()) == e::error::invalid_argument &&
        proxy_owner.subject.value == 14);
  auto empty_source = registered.capability<probe_contract<3>>().bind(m::const_instance{});
  CHECK(!empty_source && empty_source.error() == e::error::invalid_state);
  int wrong_object = 0;
  auto mismatch =
      registered.capability<probe_contract<3>>().bind(m::view(configured, wrong_object));
  CHECK(!mismatch && mismatch.error() == e::error::invalid_argument);
  CHECK(m::resolve(configured, registered.id()).capability<probe_contract<3>>().binding->data ==
        17);

  auto separate = m::create_registry();
  CHECK(m::registration::type<capability_subject>(separate)
            .name("capability_subject")
            .guid(subject_guid)
            .capability<probe_contract<3>>(29)
            .property<&capability_subject::value>(e::property_id{1}, "remote_value")
            .commit()
            .ok());
  CHECK(m::freeze(separate).ok());
  CHECK(m::resolve<capability_subject>(separate).capability<probe_contract<3>>().binding->data ==
        29);
  CHECK(registered.capability<probe_contract<3>>().binding->data == 17);
  auto cross_registry = registered.capability<probe_contract<3>>().bind(m::view(separate, object));
  CHECK(!cross_registry && cross_registry.error() == e::error::invalid_argument);

  CHECK(registry_reassociation(configured, separate) == 0);

  auto duplicate = m::create_registry();
  CHECK(m::registration::type<capability_subject>(duplicate)
            .name("capability_subject")
            .guid(subject_guid)
            .capability<probe_contract<3>>(17)
            .capability<probe_contract<3>>(29)
            .commit() == e::error::invalid_argument);
  CHECK(m::freeze(duplicate).ok());
  CHECK(!m::resolve(duplicate, subject_guid));

  auto rejected = m::create_registry();
  CHECK(m::registration::type<capability_subject>(rejected)
            .name("capability_subject")
            .guid(subject_guid)
            .capability<probe_contract<3>>(42)
            .capability<probe_contract<1>>(0)
            .commit() == e::error::invalid_argument);
  CHECK(m::freeze(rejected).ok());
  CHECK(!m::resolve(rejected, subject_guid));

  auto registry = m::create_registry();
  CHECK(registry);
  CHECK(m::registration::type<document>(registry)
            .property<&document::sequence>(gneiss::property_id{1}, "sequence")
            .property<&document::mapping>(gneiss::property_id{2}, "mapping")
            .commit()
            .ok());
  CHECK(m::registration::type<non_default>(registry)
            .property<&non_default::number>(gneiss::property_id{1}, "number")
            .commit()
            .ok());
  CHECK(m::registration::type<variant_document>(registry)
            .property<&variant_document::entries>(gneiss::property_id{1}, "entries")
            .property<&variant_document::selected>(gneiss::property_id{2}, "selected")
            .commit()
            .ok());
  CHECK(m::registration::type<throwing_value>(registry).commit().ok());
  CHECK(m::registration::type<mapped_value>(registry)
            .property<&mapped_value::number>(gneiss::property_id{1}, "number")
            .commit()
            .ok());
  CHECK((m::registration::type<mapped_owner>(registry)
             .property<&mapped_owner::get, &mapped_owner::set>(gneiss::property_id{1}, "item")
             .commit()
             .ok()));
  CHECK(m::freeze(registry).ok());
  mapped_owner owner;
  auto owner_view = m::view(registry, owner);
  auto item = owner_view.template capability<gneiss::meta::cap::object>()->member("item");
  CHECK(item);
  CHECK(item->set(e::value{std::int64_t{-1}}) == e::error::invalid_argument);
  CHECK(owner.stored.number == 7);
  CHECK(item->set(e::value{std::int64_t{12}}).ok());
  CHECK(owner.stored.number == 12);

  // 整体转换不改变结构类别，也不改变默认 JSON 的对象格式。
  mapped_value mapped;
  auto mapped_view = m::view(registry, mapped);
  CHECK(mapped_view.type().kind() == m::type_kind::object);
  CHECK(mapped_view.read_value() && *mapped_view.read_value() == e::value{std::int64_t{7}});
  CHECK(mapped_view.assign(e::value{std::int64_t{9}}).ok());
  CHECK(mapped.number == 9);
  CHECK(mapped_view.assign(e::value{std::string{"wrong"}}) == e::error::invalid_argument);
  CHECK(mapped.number == 9);
  auto mapped_bytes =
      e::serialization::json::encode_bytes(e::serialization::write_context{registry}, mapped);
  CHECK(mapped_bytes);
  auto mapped_copy = e::serialization::json::decode<mapped_value>(
      e::serialization::read_context{registry}, *mapped_bytes);
  CHECK(mapped_copy && mapped_copy->number == 9);
  const std::string mapped_json(reinterpret_cast<const char*>(mapped_bytes->data()),
                                mapped_bytes->size());
  CHECK(mapped_json.find("number") != std::string::npos);
  // 静态表示独立于 value 转换与注册；空冻结表也可处理原生类型。
  auto native_registry = m::create_registry();
  CHECK(native_registry && m::freeze(native_registry).ok());
  e::serialization::write_context adapted_write{native_registry};
  e::serialization::read_context adapted_read{native_registry};
  auto represented = m::resolve<represented_value>(native_registry);
  CHECK(query<m::cap::representation>(represented));
  CHECK(!query<e::serialization::cap::reference_snapshot>(represented));
  CHECK(!m::detail::ops_of<represented_value>().query_static_capability);
  auto adapted_bytes = e::serialization::json::encode_bytes(adapted_write, represented_value{9});
  CHECK(adapted_bytes);
  CHECK(std::string(reinterpret_cast<const char*>(adapted_bytes->data()), adapted_bytes->size()) ==
        "9");
  auto adapted_copy =
      e::serialization::json::decode<represented_value>(adapted_read, *adapted_bytes);
  CHECK(adapted_copy && adapted_copy->number == 9);

  document source;
  auto view = m::view(registry, source);
  auto sequence = view.template capability<gneiss::meta::cap::object>()
                      ->member("sequence")
                      ->try_borrow()
                      .as_sequence();
  CHECK(sequence && sequence->resize(3).ok());
  CHECK(sequence->at(2)->assign(e::value{9.0F}).ok());
  CHECK(sequence->at(3).error() == e::error::not_found);
  source.sequence.fail_resize = true;
  CHECK(gneiss::test_support::throws<std::bad_alloc>([&] { (void)sequence->resize(4); }));
  CHECK(source.sequence.values.size() == 3);
  source.sequence.fail_resize = false;
  source.sequence.fail_length = true;
  CHECK(gneiss::test_support::throws<std::length_error>([&] { (void)sequence->resize(4); }));
  CHECK(sequence->size() == 3);
  source.sequence.fail_length = false;
  std::vector<float> bounded{1.0F};
  auto bounded_view = m::view(registry, bounded);
  CHECK(bounded_view.as_sequence()->resize(bounded.max_size() + 1) == e::error::invalid_argument);
  CHECK(bounded.size() == 1);
  auto mapping = view.template capability<gneiss::meta::cap::object>()
                     ->member("mapping")
                     ->try_borrow()
                     .as_associative();
  CHECK(mapping && *mapping->keys() == std::vector<std::string>({"a", "z"}));
  CHECK(mapping->find("missing").error() == e::error::not_found);
  auto encoded = gneiss::serialization::json::encode_bytes(
      gneiss::serialization::write_context{registry}, source);
  CHECK(encoded);
  auto decoded = gneiss::serialization::json::decode<document>(
      gneiss::serialization::read_context{registry}, *encoded);
  CHECK(decoded && decoded->sequence.values == source.sequence.values &&
        decoded->mapping.values == source.mapping.values);
  CHECK(mapping->insert("added")->assign(e::value{5.0F}).ok());
  CHECK(mapping->erase("added").ok());
  CHECK(mapping->clear().ok() && source.mapping.values.empty());

  readonly_numbers readonly;
  auto readonly_view = m::view(registry, readonly);
  auto readable = readonly_view.as_const().as_sequence();
  CHECK(readable && std::get<float>(readable->at(0)->read_value()->payload) == 3);
  CHECK(readonly_view.as_sequence()->at(0).error() == e::error::unsupported);
  CHECK(readonly_view.as_sequence()->resize(3) == e::error::unsupported);
  dictionary<false> readonly_mapping;
  auto map_view = m::view(registry, readonly_mapping);
  CHECK(map_view.as_const().as_associative()->find("a"));
  CHECK(map_view.as_associative()->find("a").error() == e::error::unsupported);
  CHECK(map_view.as_associative()->insert("b").error() == e::error::unsupported);
  CHECK(map_view.as_associative()->erase("a") == e::error::unsupported);
  CHECK(map_view.as_associative()->clear() == e::error::unsupported);

  std::vector<non_default> values;
  values.emplace_back(7.0F);
  auto values_view = m::view(registry, values);
  CHECK(values_view.as_sequence()->at(0)->template capability<gneiss::meta::cap::object>()->member(
      "number"));
  CHECK(values_view.as_sequence()->resize(2) == e::error::unsupported);
  std::map<std::string, non_default> non_default_map;
  non_default_map.try_emplace("x", 7.0F);
  auto non_default_map_view = m::view(registry, non_default_map);
  CHECK(non_default_map_view.as_associative()->find("x"));
  CHECK(non_default_map_view.as_associative()->insert("y").error() == e::error::unsupported);
  std::array<non_default, 1> fixed{non_default{8.0F}};
  auto fixed_view = m::view(registry, fixed);
  CHECK(fixed_view.as_sequence()->at(0));
  CHECK(fixed_view.as_sequence()->resize(2) == e::error::invalid_argument);
  choice selected{std::int32_t{42}};
  auto selected_instance = m::view(registry, selected);
  auto variant = selected_instance.as_variant();
  auto variant_type = m::resolve<choice>(registry).capability<m::cap::variant>();
  CHECK(variant && variant_type.alternative_count() == 2 && *variant->index() == 0);
  CHECK(variant_type.alternative(0) &&
        variant_type.alternative(2).error() == e::error::invalid_argument);
  auto choice_bytes = gneiss::serialization::json::encode_bytes(
      gneiss::serialization::write_context{registry}, selected);
  CHECK(choice_bytes);
  auto reordered = gneiss::serialization::json::decode<reordered_choice>(
      gneiss::serialization::read_context{registry}, *choice_bytes);
  CHECK(reordered && reordered->index() == 1 && std::get<1>(*reordered) == 42);
  CHECK(variant->select(1).ok());
  CHECK(variant->value()->assign(e::value{std::string{"hello"}}).ok());
  CHECK(std::get<1>(selected) == "hello");
  CHECK(variant->select(2) == e::error::invalid_argument && *variant->index() == 1);
  auto text_bytes = gneiss::serialization::json::encode_bytes(
      gneiss::serialization::write_context{registry}, selected);
  CHECK(text_bytes);
  auto text_copy = gneiss::serialization::json::decode<choice>(
      gneiss::serialization::read_context{registry}, *text_bytes);
  CHECK(text_copy && *text_copy == selected);
  for (std::string_view invalid : {R"({"$kind":"missing","$content":1})", R"({"$kind":"number"})",
                                   R"({"$kind":"number","$content":"wrong"})",
                                   R"({"$kind":"number","$content":1,"extra":2})"}) {
    auto decoded_choice = gneiss::serialization::json::decode<choice>(
        gneiss::serialization::read_context{registry},
        std::as_bytes(std::span(invalid.data(), invalid.size())));
    CHECK(!decoded_choice && decoded_choice.error().error == e::error::invalid_argument);
  }
  std::variant<int, double> unlabelled{3};
  auto unlabelled_view = m::view(registry, unlabelled);
  CHECK(unlabelled_view.as_variant()->select(1).ok());
  auto unlabelled_bytes = gneiss::serialization::json::encode_bytes(
      gneiss::serialization::write_context{registry}, unlabelled);
  CHECK(!unlabelled_bytes && unlabelled_bytes.error().error == e::error::unsupported);
  std::variant<int, non_default> cannot_construct{4};
  auto non_default_variant = m::view(registry, cannot_construct);
  CHECK(non_default_variant.as_variant()->select(1) == e::error::unsupported);
  CHECK(std::get<0>(cannot_construct) == 4);
  // 原生类型能力与注册独立；未注册对象可以借用，但不能伪装成空对象持久化。
  auto empty_registry = m::create_registry();
  CHECK(empty_registry && m::freeze(empty_registry).ok());
  auto lazy = m::view(empty_registry, cannot_construct);
  CHECK(lazy.as_variant()->value()->read_value()->kind() == e::value_kind::int64);
  cannot_construct.emplace<1>(1.0F);
  auto unknown_object = lazy.as_variant()->value();
  CHECK(unknown_object && unknown_object->type().kind() == m::type_kind::object);
  CHECK(unknown_object->as_const()
            .type()
            .template capability<gneiss::meta::cap::object>()
            .properties()
            .empty());
  CHECK(m::resolve<decltype(cannot_construct)>(empty_registry));
  auto rejected_object = gneiss::serialization::json::encode_bytes(
      gneiss::serialization::write_context{empty_registry}, std::get<1>(cannot_construct));
  CHECK(!rejected_object);
  std::vector<non_default> unknown_elements;
  unknown_elements.emplace_back(1.0F);
  auto unknown_sequence = m::resolve<decltype(unknown_elements)>(empty_registry);
  CHECK(unknown_sequence && unknown_sequence.capability<m::cap::sequence>().element_type());
  auto unknown_view = m::view(empty_registry, unknown_elements);
  CHECK(unknown_view.as_sequence()->at(0));
  throwing_choice throwing_source{std::in_place_index<1>};
  throwing_choice valueless{1};
  try {
    valueless = std::move(throwing_source);
    CHECK(false);
  } catch (int) {
  }
  auto valueless_instance = m::view(registry, valueless);
  auto valueless_view = valueless_instance.as_variant();
  CHECK(valueless_view && valueless_view->valueless());
  CHECK(valueless_view->index().error() == e::error::invalid_state);
  CHECK(valueless_view->value().error() == e::error::invalid_state);
  auto failed_bytes = gneiss::serialization::json::encode_bytes(
      gneiss::serialization::write_context{registry}, valueless);
  CHECK(!failed_bytes && failed_bytes.error().error == e::error::invalid_state);
  CHECK(valueless_view->select(0).ok() && !valueless_view->valueless());
  variant_document nested{{choice{std::int32_t{7}}, choice{std::string{"text"}}},
                          choice{std::string{"selected"}}};
  auto nested_bytes = gneiss::serialization::json::encode_bytes(
      gneiss::serialization::write_context{registry}, nested);
  CHECK(nested_bytes);
  auto nested_copy = gneiss::serialization::json::decode<variant_document>(
      gneiss::serialization::read_context{registry}, *nested_bytes);
  CHECK(nested_copy && nested_copy->entries == nested.entries &&
        nested_copy->selected == nested.selected);
  return 0;
}
