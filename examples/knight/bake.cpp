// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include <algorithm>
#include <fstream>
#include <ozz/animation/offline/animation_builder.h>
#include <ozz/animation/offline/raw_animation.h>
#include <ozz/animation/runtime/animation.h>
#include <ozz/base/io/archive.h>
#include <ozz/base/io/stream.h>
#include <span>

namespace {
struct key {
  unsigned joint, channel;
  float time, x, y, z, w{};
};
#include "tracks.h"

bool save(std::ostream& output, const char* name, std::span<const key> keys) {
  ozz::animation::offline::RawAnimation raw;
  raw.duration = 0;
  raw.tracks.resize(41);
  for (auto k : keys) {
    auto& track = raw.tracks.at(k.joint);
    raw.duration = std::max(raw.duration, k.time);
    if (k.channel == 0)
      track.translations.push_back({k.time, {k.x, k.y, k.z}});
    else if (k.channel == 1)
      track.rotations.push_back({k.time, {k.x, k.y, k.z, k.w}});
    else
      track.scales.push_back({k.time, {k.x, k.y, k.z}});
  }
  auto clip = ozz::animation::offline::AnimationBuilder{}(raw);
  if (!clip)
    return false;
  ozz::io::MemoryStream bytes;
  {
    ozz::io::OArchive out(&bytes);
    out << *clip;
  }
  if (bytes.Seek(0, ozz::io::Stream::kSet) != 0)
    return false;
  output << "constexpr unsigned char " << name << "[] = {";
  unsigned char value{};
  for (size_t i = 0; i < bytes.Size(); ++i) {
    if (bytes.Read(&value, 1) != 1)
      return false;
    if (i % 32 == 0)
      output << '\n';
    output << unsigned(value) << ',';
  }
  output << "};\n";
  return bool(output);
}
}
int main(int argc, char** argv) {
  if (argc != 2)
    return 2;
  std::ofstream out(argv[1], std::ios::binary);
  out << "constexpr char clip_layout[] = \"" << track_layout << "\";\n";
  if (!save(out, "idle", Idle) || !save(out, "walking", Walking_A))
    return 1;
  out.close();
  return out ? 0 : 1;
}
