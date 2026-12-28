// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include <algorithm>
#include <caors/serialization/json.h>
#include <caors/serialization/messagepack.h>
#include <cmath>
#include <gneiss/resource/media/material_io.h>
#include <gneiss/resource/media/media.h>
#include <set>

namespace gneiss {
namespace {
using caors::value;
namespace ser = caors::serialization;
constexpr auto af05 = caors::stable_type_id::literal("507a9d4d-9917-4ae5-a437-77a203408590");
constexpr auto af06 = caors::stable_type_id::literal("16929372-a038-4afd-84de-4d0eef3b4dd5");
constexpr auto domain = caors::guid::literal("a53d4efa-e03c-4721-b829-0fb8708aad94");
constexpr auto positional = caors::sequence_mode::positional;
constexpr auto identified = caors::sequence_mode::identified;
constexpr std::size_t maximum = 4096;
const value& field(const value& v, std::string_view name) {
  static const value empty;
  auto* f = v.find_field(name);
  return f ? f->content : empty;
}
bool record(const value& v, caors::guid type, std::size_t count) {
  auto* r = v.as_record();
  return r && r->type == type && r->fields.size() == count;
}
std::optional<std::string> text(const value& v) {
  auto* s = v.as_string();
  if (!s || s->empty() || s->find('\0') != s->npos)
    return {};
  return std::string(s->data(), s->size());
}
std::optional<value> pack(const material_value& v) {
  if (auto f = std::get_if<float>(&v)) {
    if (!std::isfinite(*f))
      return {};
    return *value::tagged(caors::scoped_tag{domain, 1}, value{*f});
  }
  if (auto image = std::get_if<asset::ref<texture>>(&v)) {
    if (image->empty())
      return {};
    return *value::tagged(caors::scoped_tag{domain, 3}, value{image->id()});
  }
  if (auto d = std::get_if<sampler_desc>(&v)) {
    if (!d->valid())
      return {};
    if (*d == sampler_desc::uniform(d->min_filter))
      return *value::tagged(caors::scoped_tag{domain, 4},
                            value{static_cast<std::uint64_t>(d->min_filter)});
    caors::sequence_element fields[5]{};
    fields[0].content = value{static_cast<std::uint64_t>(d->min_filter)};
    fields[1].content = value{static_cast<std::uint64_t>(d->mag_filter)};
    fields[2].content = value{static_cast<std::uint64_t>(d->mip_filter)};
    fields[3].content = value{static_cast<std::uint64_t>(d->address_u)};
    fields[4].content = value{static_cast<std::uint64_t>(d->address_v)};
    return *value::tagged(caors::scoped_tag{domain, d->base_level_only ? 6u : 5u},
                          *value::sequence(positional, fields));
  }
  const auto& vec = std::get<caors::vec4>(v);
  caors::sequence_element elements[4]{};
  for (int i = 0; i < 4; ++i) {
    if (!std::isfinite(vec[i]))
      return {};
    elements[i].content = value{vec[i]};
  }
  return *value::tagged(caors::scoped_tag{domain, 2}, *value::sequence(positional, elements));
}
std::optional<material_value> unpack(const value& v) {
  auto t = v.as_tagged();
  if (!t)
    return {};
  auto tag = std::get_if<caors::scoped_tag>(&t->tag);
  if (!tag || tag->domain != domain)
    return {};
  if (tag->id == 1) {
    auto f = t->content.get_if<float>();
    if (f && std::isfinite(*f))
      return *f;
    return {};
  }
  if (tag->id == 3) {
    auto id = t->content.get_if<caors::guid>();
    if (!id || !*id)
      return {};
    return asset::ref<texture>{*id};
  }
  if (tag->id == 4) {
    auto mode = t->content.get_if<std::uint64_t>();
    if (!mode || (*mode != 1 && *mode != 2))
      return {};
    return sampler_desc::uniform(static_cast<sampler_filter>(*mode));
  }
  auto seq = t->content.as_sequence();
  if (tag->id == 5 || tag->id == 6) {
    if (!seq || seq->mode() != positional || seq->size() != 5)
      return {};
    std::uint32_t fields[5]{};
    std::size_t i = 0;
    for (auto& item : seq->values()) {
      auto n = item.get_if<std::uint64_t>();
      if (!n || *n > UINT32_MAX)
        return {};
      fields[i++] = static_cast<std::uint32_t>(*n);
    }
    sampler_desc d{static_cast<sampler_filter>(fields[0]),  static_cast<sampler_filter>(fields[1]),
                   static_cast<sampler_filter>(fields[2]),  static_cast<sampler_address>(fields[3]),
                   static_cast<sampler_address>(fields[4]), tag->id == 6};
    if (!d.valid())
      return {};
    return d;
  }
  if (tag->id != 2 || !seq || seq->mode() != positional || seq->size() != 4)
    return {};
  caors::vec4 result{};
  int i = 0;
  for (auto& item : seq->values()) {
    auto f = item.get_if<float>();
    if (!f || !std::isfinite(*f))
      return {};
    result[i++] = *f;
  }
  return result;
}
}
std::optional<material_template> decode_material_template(const value& root) {
  auto shader = field(root, "shader").get_if<caors::guid>();
  std::vector<material_pass> passes;
  if (auto list = field(root, "passes").as_sequence()) {
    if (list->mode() != positional || list->empty() || list->size() > 256)
      return {};
    for (auto& item : list->values()) {
      auto usage = text(field(item, "usage"));
      auto program = text(field(item, "program"));
      if (!usage || !program)
        return {};
      material_pass pass{std::move(*usage), std::move(*program)};
      std::size_t count = 2;
      if (auto f = item.find_field("features")) {
        auto entries = f->content.as_map();
        if (!entries || entries->entries.empty() || entries->entries.size() > 64)
          return {};
        for (auto& entry : entries->entries) {
          auto id = entry.key.get_if<caors::guid>();
          auto number = entry.content.get_if<std::uint64_t>();
          if (!id || !*id || !number || *number > UINT32_MAX ||
              !pass.features.emplace(*id, static_cast<std::uint32_t>(*number)).second)
            return {};
        }
        ++count;
      }
      if (auto f = item.find_field("featureParameters")) {
        auto entries = f->content.as_map();
        if (!entries || entries->entries.empty() ||
            entries->entries.size() + pass.features.size() > 64)
          return {};
        for (auto& entry : entries->entries) {
          auto id = entry.key.get_if<caors::guid>();
          auto param = entry.content.get_if<caors::guid>();
          if (!id || !*id || !param || !*param || pass.features.contains(*id) ||
              !pass.feature_parameters.emplace(*id, *param).second)
            return {};
        }
        ++count;
      }
      if (auto f = item.find_field("selections")) {
        auto rows = f->content.as_sequence();
        if (!rows || rows->mode() != positional || rows->empty() || rows->size() > 64 ||
            pass.feature_parameters.empty())
          return {};
        for (auto& row : rows->values()) {
          auto values = field(row, "values").as_sequence();
          auto key = field(row, "key").get_if<caors::shared_byte_buffer>();
          if (!record(row, {}, 2) || !values || values->mode() != positional ||
              values->size() != pass.feature_parameters.size() || !key || key->view().empty() ||
              key->view().size() > 4096)
            return {};
          std::vector<std::uint32_t> tuple;
          for (auto& element : values->values()) {
            auto v = element.get_if<std::uint64_t>();
            if (!v || *v > UINT32_MAX)
              return {};
            tuple.push_back(static_cast<std::uint32_t>(*v));
          }
          if (!pass.selections
                   .emplace(std::move(tuple),
                            std::vector<std::byte>(key->view().begin(), key->view().end()))
                   .second)
            return {};
        }
        ++count;
      }
      if (auto f = item.find_field("selection")) {
        if (!pass.feature_parameters.empty())
          return {};
        auto bytes = f->content.get_if<caors::shared_byte_buffer>();
        if (!bytes || bytes->view().empty() || bytes->view().size() > 4096 || pass.features.empty())
          return {};
        pass.selection.assign(bytes->view().begin(), bytes->view().end());
        ++count;
      }
      if (auto f = item.find_field("state")) {
        auto& state = f->content;
        auto depth = field(state, "depth").get_if<std::uint64_t>();
        auto write = field(state, "writeDepth").get_if<bool>();
        auto blend = field(state, "blend").get_if<std::uint64_t>();
        auto raster = state.find_field("raster");
        if (!record(state, {}, raster ? 4 : 3) || !depth || !write || !blend ||
            *depth > UINT32_MAX || *blend > UINT32_MAX)
          return {};
        pass.state = {static_cast<depth_compare>(*depth), *write, static_cast<color_blend>(*blend)};
        if (raster) {
          auto& r = raster->content;
          auto cull = field(r, "cull").get_if<std::uint64_t>();
          auto front = field(r, "front").get_if<std::uint64_t>();
          auto constant = field(r, "constant").get_if<std::int64_t>();
          auto slope = field(r, "slope").get_if<float>();
          auto clamp = field(r, "clamp").get_if<float>();
          if (!record(r, {}, 5) || !cull || !front || !constant || !slope || !clamp ||
              *cull > UINT32_MAX || *front > UINT32_MAX || *constant < INT32_MIN ||
              *constant > INT32_MAX)
            return {};
          pass.state.raster = {static_cast<face_culling>(*cull), static_cast<front_winding>(*front),
                               static_cast<std::int32_t>(*constant), *slope, *clamp};
        }
        if (!pass.state.valid())
          return {};
        ++count;
      }
      if (auto f = item.find_field("shader")) {
        auto id = f->content.get_if<caors::guid>();
        if (!id || !*id)
          return {};
        pass.shader = asset::ref<shader_archive>{*id};
        ++count;
      }
      if (auto f = item.find_field("fields")) {
        auto entries = f->content.as_map();
        if (!entries || entries->entries.size() > maximum)
          return {};
        for (auto& entry : entries->entries) {
          auto id = entry.key.get_if<caors::guid>();
          auto path = text(entry.content);
          if (!id || !path || !pass.fields.emplace(*id, std::move(*path)).second)
            return {};
        }
        ++count;
      }
      if (auto f = item.find_field("bindings")) {
        auto entries = f->content.as_map();
        if (!entries || entries->entries.size() > 32)
          return {};
        std::set<std::uint64_t> a, b;
        for (auto& entry : entries->entries) {
          auto id = entry.key.get_if<caors::guid>();
          auto native = field(entry.content, "spirv").get_if<std::uint64_t>();
          auto web = field(entry.content, "wgsl").get_if<std::uint64_t>();
          if (!id || !record(entry.content, {}, 2) || !native || !web || *native > UINT32_MAX ||
              *web > UINT32_MAX || !a.insert(*native).second || !b.insert(*web).second ||
              !pass.bindings
                   .emplace(*id, material_binding{static_cast<std::uint32_t>(*native),
                                                  static_cast<std::uint32_t>(*web)})
                   .second)
            return {};
        }
        ++count;
      }
      if (!record(item, {}, count))
        return {};
      passes.push_back(std::move(pass));
    }
  } else if (auto legacy = text(field(root, "program")))
    passes.push_back({"default", std::move(*legacy)});
  auto params = field(root, "parameters").as_sequence();
  if (!record(root, af05.value(), 3) || !shader || !*shader || passes.empty() || !params ||
      params->mode() != identified || params->empty() || params->size() > maximum)
    return {};
  material_template result{asset::ref<shader_archive>{*shader}, std::move(passes), {}};
  std::set<std::string> names, fields;
  std::set<std::uint64_t> native, web;
  std::map<caors::guid, material_binding> legacy_bindings;
  for (std::size_t params_index = 0; params_index < params->size(); ++params_index) {
    const auto item_id = *params->identity_at(params_index);
    const auto& v = (*params)[params_index];
    std::optional<std::string> name;
    if (auto f = v.find_field("name")) {
      name = text(f->content);
      if (!name || !names.insert(*name).second)
        return {};
    }
    auto path = text(field(v, "field"));
    auto initial = unpack(field(v, "initial"));
    bool resource = initial && (std::holds_alternative<asset::ref<texture>>(*initial) ||
                                std::holds_alternative<sampler_desc>(*initial));

    auto mapped = v.find_field("spirv") || v.find_field("wgsl");
    if (mapped) {
      auto a = field(v, "spirv").get_if<std::uint64_t>();
      auto b = field(v, "wgsl").get_if<std::uint64_t>();
      if (!resource || !a || !b || *a > UINT32_MAX || *b > UINT32_MAX ||
          !native.insert(*a).second || !web.insert(*b).second)
        return {};
      legacy_bindings.emplace(item_id, material_binding{static_cast<std::uint32_t>(*a),
                                                        static_cast<std::uint32_t>(*b)});
    }
    bool shared = v.find_field("field") != nullptr;
    if (!record(v, {}, 1u + unsigned(shared) + unsigned(name.has_value()) + (mapped ? 2u : 0u)) ||
        (shared && (!path || !fields.insert(*path).second)) || !initial)
      return {};
    result.parameters.push_back({item_id, std::move(name), path.value_or(""), *initial});
  }
  std::set<caors::guid> used;
  for (auto& pass : result.passes) {
    if (!legacy_bindings.empty()) {
      if (!pass.bindings.empty() || !pass.fields.empty() || !pass.shader.empty())
        return {};
      pass.bindings = legacy_bindings;
    }
    if (!pass.feature_parameters.empty()) {
      auto defaults = feature_tuple(result, pass);
      if (!defaults || (!pass.selections.empty() && !pass.selections.contains(*defaults)))
        return {};
      for (auto& [id, parameter] : pass.feature_parameters)
        used.insert(parameter);
    }
    std::set<std::string_view> destinations;
    std::size_t local = 0, resources = 0;
    for (auto& p : result.parameters) {
      auto path = pass.path(p);
      if (path.empty())
        continue;
      if (!destinations.insert(path).second)
        return {};
      if (p.field.empty())
        ++local;
      used.insert(p.id);
      if (std::holds_alternative<asset::ref<texture>>(p.initial) ||
          std::holds_alternative<sampler_desc>(p.initial)) {
        if (!pass.bindings.empty() && !pass.bindings.contains(p.id))
          return {};
        ++resources;
      }
    }
    if (destinations.empty() || local != pass.fields.size() ||
        (!pass.bindings.empty() && pass.bindings.size() != resources))
      return {};
  }
  if (used.size() != result.parameters.size())
    return {};
  return result;
}
namespace {
bool valid_uv(caors::guid slot, const texture_uv& uv) {
  if (!slot || uv.set > 1 || !std::isfinite(uv.rotation) || !std::isfinite(uv.offset.x) ||
      !std::isfinite(uv.offset.y) || !std::isfinite(uv.scale.x) || !std::isfinite(uv.scale.y))
    return false;
  constexpr auto normal_map = caors::guid::literal("11a06555-0ee9-4bc8-94b9-a738c855aa14");
  return slot != normal_map || (!uv.set && uv.rotation == 0 && uv.scale.x > 0 && uv.scale.y > 0);
}
}
std::optional<material> decode_material(const value& root) {
  auto base = field(root, "template").get_if<caors::guid>();
  auto overrides = field(root, "overrides").as_map();
  auto* alpha = root.find_field("alpha");
  auto* sides = root.find_field("sides");
  auto* coordinates = root.find_field("coordinates");
  if (!record(root, af06.value(), 2u + bool(alpha) + bool(sides) + bool(coordinates)) || !base ||
      !*base || !overrides || overrides->entries.size() > maximum)
    return {};
  material result{asset::ref<material_template>{*base}, {}};
  if (alpha) {
    auto mode = alpha->content.get_if<std::uint64_t>();
    if (!mode || (*mode != 1 && *mode != 2))
      return {};
    result.alpha = static_cast<surface_alpha>(*mode);
  }
  if (sides) {
    auto mode = sides->content.get_if<std::uint64_t>();
    if (!mode || (*mode != 1 && *mode != 2))
      return {};
    result.sides = static_cast<surface_sides>(*mode);
  }
  if (coordinates) {
    auto* map = coordinates->content.as_map();
    if (!map || map->entries.empty() || map->entries.size() > 5)
      return {};
    for (const auto& entry : map->entries) {
      auto* slot = entry.key.get_if<caors::guid>();
      auto* seq = entry.content.as_sequence();
      if (!slot || !seq || seq->mode() != positional || seq->size() != 6)
        return {};
      auto* set = (*seq)[0].get_if<std::uint64_t>();
      if (!set || *set > 1)
        return {};
      texture_uv uv;
      uv.set = static_cast<std::uint32_t>(*set);
      std::size_t i = 1;
      for (auto* target : {&uv.offset.x, &uv.offset.y, &uv.scale.x, &uv.scale.y, &uv.rotation}) {
        auto* f = (*seq)[i++].get_if<float>();
        if (!f)
          return {};
        *target = *f;
      }
      if (!valid_uv(*slot, uv) || !result.coordinates.emplace(*slot, uv).second)
        return {};
    }
  }
  for (auto& entry : overrides->entries) {
    auto id = entry.key.get_if<caors::guid>();
    auto v = unpack(entry.content);
    if (!id || !*id || !v || !result.overrides.emplace(*id, *v).second)
      return {};
  }
  return result;
}
std::optional<value> encode_material(const material_template& definition) {
  if (definition.passes.empty() || definition.passes.size() > 256 ||
      definition.parameters.size() > maximum)
    return {};
  std::vector<caors::sequence_element> passes;
  for (auto& pass : definition.passes) {
    auto usage = value::text(pass.usage);
    auto program = value::text(pass.program);
    if (!usage || !program)
      return {};
    std::vector<caors::record_field> fields{{"usage", *usage}, {"program", *program}};
    if (!pass.state.valid())
      return {};
    if (pass.state != material_state{}) {
      std::vector<caors::record_field> state = {
          {"depth", value{static_cast<std::uint64_t>(pass.state.depth)}},
          {"writeDepth", value{pass.state.write_depth}},
          {"blend", value{static_cast<std::uint64_t>(pass.state.blend)}}};
      auto& r = pass.state.raster;
      if (r != material_raster{}) {
        caors::record_field raster[] = {{"cull", value{static_cast<std::uint64_t>(r.cull)}},
                                        {"front", value{static_cast<std::uint64_t>(r.front)}},
                                        {"constant", value{std::int64_t{r.constant}}},
                                        {"slope", value{r.slope}},
                                        {"clamp", value{r.clamp}}};
        state.push_back({"raster", *value::record({}, raster)});
      }
      fields.push_back({"state", *value::record({}, state)});
    }
    if (!pass.shader.empty())
      fields.push_back({"shader", value{pass.shader.id()}});
    if (!pass.features.empty()) {
      std::vector<caors::map_entry> entries;
      for (auto [id, number] : pass.features)
        entries.push_back({value{id}, value{std::uint64_t{number}}});
      fields.push_back({"features", *value::map(entries)});
    }
    if (!pass.feature_parameters.empty()) {
      std::vector<caors::map_entry> entries;
      for (auto [id, parameter] : pass.feature_parameters)
        entries.push_back({value{id}, value{parameter}});
      fields.push_back({"featureParameters", *value::map(entries)});
    }
    if (!pass.selections.empty()) {
      std::vector<caors::sequence_element> rows;
      for (auto& [tuple, key] : pass.selections) {
        std::vector<caors::sequence_element> values;
        for (auto v : tuple)
          values.push_back({{}, value{std::uint64_t{v}}});
        caors::record_field row[] = {{"values", *value::sequence(positional, values)},
                                     {"key", value{caors::shared_byte_buffer::copy(key)}}};
        rows.push_back({{}, *value::record({}, row)});
      }
      fields.push_back({"selections", *value::sequence(positional, rows)});
    }
    if (!pass.selection.empty())
      fields.push_back({"selection", value{caors::shared_byte_buffer::copy(pass.selection)}});
    if (!pass.fields.empty()) {
      std::vector<caors::map_entry> entries;
      for (auto& [id, path] : pass.fields) {
        auto name = value::text(path);
        if (!name)
          return {};
        entries.push_back({value{id}, *name});
      }
      fields.push_back({"fields", *value::map(entries)});
    }
    if (!pass.bindings.empty()) {
      std::vector<caors::map_entry> entries;
      for (auto& [id, pair] : pass.bindings) {
        caors::record_field slots[] = {{"spirv", value{std::uint64_t{pair.spirv}}},
                                       {"wgsl", value{std::uint64_t{pair.wgsl}}}};
        entries.push_back({value{id}, *value::record({}, slots)});
      }
      fields.push_back({"bindings", *value::map(entries)});
    }
    passes.push_back({{}, *value::record({}, fields)});
  }
  std::vector<caors::sequence_element> params;
  for (auto& p : definition.parameters) {
    auto initial = pack(p.initial);
    auto path = value::text(p.field);
    if (!initial || !path)
      return {};
    std::vector<caors::record_field> fields{{"initial", *initial}};
    if (!p.field.empty())
      fields.push_back({"field", *path});
    if (p.name) {
      auto name = value::text(*p.name);
      if (!name)
        return {};
      fields.push_back({"name", *name});
    }
    params.push_back({p.id, *value::record({}, fields)});
  }
  auto sequence = value::sequence(identified, params);
  if (!sequence)
    return {};
  caors::record_field fields[] = {{"shader", value{definition.shader.id()}},
                                  {"passes", *value::sequence(positional, passes)},
                                  {"parameters", *sequence}};
  auto root = value::record(af05.value(), fields);
  auto decoded = root ? decode_material_template(*root) : std::nullopt;
  if (!decoded)
    return {};
  return *root;
}
std::optional<value> encode_material(const material& instance) {
  if (instance.base.empty() || instance.overrides.size() > maximum)
    return {};
  std::vector<caors::map_entry> entries;
  for (auto& [id, v] : instance.overrides) {
    auto tagged = pack(v);
    if (!id || !tagged)
      return {};
    entries.push_back({value{id}, *tagged});
  }
  auto map = value::map(entries);
  if (!map)
    return {};
  std::vector<caors::record_field> fields{{"template", value{instance.base.id()}},
                                          {"overrides", *map}};
  if (instance.alpha > surface_alpha::blend || instance.sides > surface_sides::double_sided ||
      instance.coordinates.size() > 5)
    return {};
  if (instance.alpha != surface_alpha::opaque)
    fields.push_back({"alpha", value{static_cast<std::uint64_t>(instance.alpha)}});
  if (instance.sides != surface_sides::unchanged)
    fields.push_back({"sides", value{static_cast<std::uint64_t>(instance.sides)}});
  if (!instance.coordinates.empty()) {
    std::vector<caors::map_entry> slots;
    for (const auto& [slot, uv] : instance.coordinates) {
      if (!valid_uv(slot, uv))
        return {};
      caors::sequence_element parts[] = {{{}, value{static_cast<std::uint64_t>(uv.set)}},
                                         {{}, value{uv.offset.x}},
                                         {{}, value{uv.offset.y}},
                                         {{}, value{uv.scale.x}},
                                         {{}, value{uv.scale.y}},
                                         {{}, value{uv.rotation}}};
      slots.push_back({value{slot}, *value::sequence(positional, parts)});
    }
    fields.push_back({"coordinates", *value::map(slots)});
  }
  return *value::record(af06.value(), fields);
}
std::optional<std::vector<std::uint32_t>> feature_tuple(const material_template& definition,
                                                        const material_pass& pass,
                                                        const material* instance) {
  std::vector<std::uint32_t> values;
  for (auto& [feature, id] : pass.feature_parameters) {
    auto it = std::ranges::find(definition.parameters, id, &material_parameter::id);
    if (it == definition.parameters.end())
      return {};
    auto* input = &it->initial;
    if (instance) {
      auto override_value = instance->overrides.find(id);
      if (override_value != instance->overrides.end())
        input = &override_value->second;
    }
    auto v = std::get_if<float>(input);
    if (!v || !std::isfinite(*v) || *v < 0 || static_cast<double>(*v) > UINT32_MAX ||
        std::trunc(*v) != *v)
      return {};
    values.push_back(static_cast<std::uint32_t>(*v));
  }
  return values;
}
bool compatible_overrides(const material_template& definition, const material& instance) {
  std::size_t count = 0, coordinates = 0;
  for (auto& p : definition.parameters) {
    if (auto it = instance.coordinates.find(p.id); it != instance.coordinates.end()) {
      if (!std::holds_alternative<asset::ref<texture>>(p.initial) || !valid_uv(p.id, it->second))
        return false;
      ++coordinates;
    }
    auto item = instance.overrides.find(p.id);
    if (item == instance.overrides.end())
      continue;
    if (item->second.index() != p.initial.index())
      return false;
    ++count;
  }
  return count == instance.overrides.size() && coordinates == instance.coordinates.size();
}
namespace {
template <class T, auto Decode> struct codec {
  static caors::result<T> construct(ser::reader_node input) {
    auto root = input.materialize();
    if (root)
      if (auto value = Decode(*root))
        return std::move(*value);
    return caors::unexpected{caors::error{ser::errc::invalid_argument}};
  }
};
template <class T, auto Decode>
std::optional<T> load(const reflection_generation&, std::span<const std::byte> bytes,
                      asset::encoding format) {
  if (bytes.empty())
    return {};
  auto root = format == asset::encoding::json
                  ? ser::json::decode(
                        std::string_view{reinterpret_cast<const char*>(bytes.data()), bytes.size()})
                  : ser::messagepack::decode(bytes);
  if (!root)
    return {};
  return Decode(*root);
}
template <class T, auto Decode>
bool add(caors::meta::registry_builder& types, caors::stable_type_id type) {
  return !types.type<T>(type)
              .capability(ser::cap::codec::of<T, codec<T, Decode>>())
              .template capability<asset::loader>(
                  {asset::loader_ops::document<T, load<T, Decode>>()})
              .commit()
              .failed();
}
}
bool register_render_materials(caors::meta::registry_builder& types) {
  return add<material_template, decode_material_template>(types, af05) &&
         add<material, decode_material>(types, af06);
}
}
