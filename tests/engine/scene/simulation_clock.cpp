// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include <gneiss/function/world/simulation_clock.h>
#include <limits>

int main() {
  using namespace std::chrono_literals;
  using gneiss::simulation_clock;
  simulation_clock a, b;
  a.set_paused(true);
  if (a.advance(1s).value().steps || b.advance(1s).value().dropped_steps != 11 ||
      a.tick_index() != 0 || b.tick_index() != 4)
    return 1;
  a.set_paused(false);
  if (a.advance(10ms, 0.5).value().steps || a.advance(10ms, 2).value().steps != 1)
    return 2;
  auto frame = a.advance(50ms);
  if (!frame || frame->previous_tick != 1 || frame->steps != 3 ||
      std::abs(frame->alpha - 0.5) > 1e-12 || a.elapsed() != simulation_clock::seconds{4.0 / 60})
    return 3;

  simulation_clock replay({.fixed_delta = 10ms, .max_fixed_steps = 2, .retain_backlog = true});
  auto first = replay.advance(55ms);
  if (!first || first->steps != 2 || first->dropped_steps || first->alpha != 1)
    return 4;
  replay.set_paused(true);
  if (replay.advance(2s).value().steps)
    return 5;
  replay.set_paused(false);
  if (replay.advance(0ms).value().steps != 2 || replay.advance(0ms).value().steps != 1 ||
      replay.advance(5ms).value().steps != 1)
    return 6;

  const auto infinity = std::numeric_limits<double>::infinity();
  if (a.advance(-1ms) || a.advance(5ms, -1) || a.advance(5ms, infinity) || a.advance(5ms, 1e100) ||
      a.tick_index() != 4 || simulation_clock({.fixed_delta = 0ms}).advance(5ms))
    return 7;
  simulation_clock realtime({.fixed_delta = 10ms, .max_fixed_steps = 2});
  auto limited = realtime.advance(55ms);
  if (!limited || limited->dropped_steps != 3 || realtime.advance(5ms).value().steps != 1)
    return 8;
  return 0;
}
