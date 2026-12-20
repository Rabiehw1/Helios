/**
 * @file helios/controller_slots.h
 * @brief Retain the TV player's virtual controller identity through hotplug.
 */
#pragma once
#include <bitset>

namespace helios {
  /** @brief Prefer the client's port, falling back only if it belongs to another client. */
  template<std::size_t N>
  int reserve_slot(std::bitset<N> &used, std::size_t player) {
    if (player < N && !used[player]) {
      used.set(player);
      return static_cast<int>(player);
    }
    for (std::size_t slot = 0; slot < N; ++slot) {
      if (!used[slot]) {
        used.set(slot);
        return static_cast<int>(slot);
      }
    }
    return -1;
  }
}
