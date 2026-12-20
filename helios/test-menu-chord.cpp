/**
 * @file helios/test-menu-chord.cpp
 * @brief Deterministic controller reports, without creating a virtual gamepad.
 */
#include "menu_chord.h"
#include "controller_slots.h"

#include <cstdio>

/**
 * @brief Exercise the TV shortcut with a synthetic monotonic clock.
 * @return Zero if delivered buttons and scheduled edges match for every slot.
 */
int main() {
  using namespace std::chrono_literals;
  constexpr unsigned back = 0x20, start = 0x10, both = back | start, guide = 0x400, a = 0x1000;
  using pad = helios::menu_chord<both, guide>;
  const auto t = pad::clock::time_point {};
  pad one, two;
#define CHECK(condition) do { if (!(condition)) { std::fprintf(stderr, "Failed at %d: %s\n", __LINE__, #condition); return 1; } } while (false)

  std::bitset<3> used;
  CHECK(helios::reserve_slot(used, 1) == 1);
  CHECK(helios::reserve_slot(used, 0) == 0);
  CHECK(helios::reserve_slot(used, 1) == 2);
  CHECK(helios::reserve_slot(used, 0) == -1);
  used.reset(0);
  CHECK(helios::reserve_slot(used, 0) == 0 && used[1]);

  CHECK(one.update(start, t) == start);
  CHECK(one.update(back, t + 1ms) == back);
  CHECK(!one.deadline());
  CHECK(one.update(both, t + 2ms) == 0);
  CHECK(one.update(both | a, t + 999ms) == a);
  CHECK(one.deadline() == t + 1002ms);
  CHECK(one.update(start, t + 1001ms) == 0);
  CHECK(!one.deadline());
  CHECK(one.update(0, t + 1010ms) == 0);
  CHECK(one.update(start, t + 1020ms) == start);

  // No more packets arrive. The timer itself must deliver both edges.
  CHECK(one.update(both | a, t + 2s) == a);
  CHECK(two.update(back, t + 2s) == back);
  CHECK(one.deadline() == t + 3s);
  CHECK(one.update(one.buttons(), *one.deadline()) == (guide | a));
  CHECK(!two.deadline());
  CHECK(one.update(both, t + 3010ms) == guide);
  CHECK(one.deadline() == t + 3120ms);
  CHECK(one.update(one.buttons(), *one.deadline()) == 0);
  CHECK(one.update(both, t + 5s) == 0 && !one.deadline());
  CHECK(one.update(back, t + 6s) == 0);
  CHECK(one.update(both, t + 7s) == 0 && !one.deadline());
  CHECK(one.update(0, t + 8s) == 0);

  // Releasing the combo immediately after firing must leave a detectable pulse.
  CHECK(one.update(both, t + 9s) == 0);
  CHECK(one.update(both, t + 10s) == guide);
  CHECK(one.update(0, t + 10001ms) == guide);
  CHECK(one.update(guide | a, t + 10121ms) == (guide | a));
  CHECK(one.update(0, t + 11s) == 0);

  CHECK(two.update(both, t + 12s) == 0);
  CHECK(two.update(both | guide, t + 12200ms) == guide);
  CHECK(two.update(both, t + 13s) == 0 && !two.deadline());
  CHECK(two.update(0, t + 14s) == 0);

  // Reset on disconnect or slot recycling during both the hold and the pulse.
  CHECK(one.update(both, t + 15s) == 0);
  one = {};
  CHECK(!one.deadline() && one.buttons() == 0);
  CHECK(one.update(both, t + 16s) == 0);
  CHECK(one.update(both, t + 17s) == guide);
  one = {};
  CHECK(!one.deadline() && one.update(a, t + 18s) == a);
  std::puts("TV menu shortcut reports passed");
}
