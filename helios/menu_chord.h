/**
 * @file helios/menu_chord.h
 * @brief Per-controller shortcut for TVs that reserve the Guide button.
 */
#pragma once

#include <chrono>
#include <cstdint>
#include <optional>

namespace helios {
  /**
   * @brief Keep the native chord and synthetic Guide from toggling the same menu twice.
   * @tparam Chord Protocol mask for Back and Start together.
   * @tparam Guide Protocol mask for the virtual Guide button.
   */
  template<std::uint32_t Chord, std::uint32_t Guide>
  class menu_chord {
  public:
    using clock = std::chrono::steady_clock;  ///< Same clock as the input queue.
    using deadline_t = std::optional<clock::time_point>;  ///< Wake even if the client sends no more packets.

    /**
     * @brief Apply a new packet or repeat the last raw buttons on a timer tick.
     * @param buttons Unfiltered protocol button mask.
     * @param now Monotonic receipt time.
     * @return Buttons to report to this controller only.
     */
    std::uint32_t update(std::uint32_t buttons, clock::time_point now) {
      using namespace std::chrono_literals;
      raw = buttons;
      const bool both = (raw & Chord) == Chord;
      if (pulse && now >= *pulse) {
        pulse.reset();
      }
      // A physical Guide press takes precedence. Do not manufacture a second edge.
      if ((raw & Guide) && (both || captured)) {
        fired = true;
        pulse.reset();
      }
      if (both) {
        captured = true;
      } else if (!(raw & Chord)) {
        captured = fired = false;
      }
      if (!both || fired) {
        hold.reset();
      } else if (!hold) {
        hold = now + 1s;
      } else if (now >= *hold) {
        hold.reset();
        fired = true;
        pulse = now + 120ms;
      }
      // Suppress the trailing Start or Back when the buttons lift at different times.
      return (captured ? raw & ~Chord : raw) | (pulse ? Guide : 0U);
    }

    /**
     * @brief Return the next transition to schedule on the serialized input queue.
     * @return A time point while waiting or pulsing, otherwise no deadline.
     */
    deadline_t deadline() const {
      return pulse ? pulse : hold;
    }

    /**
     * @brief Read the last client mask for a timer tick.
     * @return Unfiltered button bits, including the real Guide state.
     */
    std::uint32_t buttons() const {
      return raw;
    }

  private:
    std::uint32_t raw = 0;  ///< Last physical report, separate from virtual output.
    bool captured = false;  ///< Consume both buttons through their release.
    bool fired = false;  ///< At most one press until both buttons are up.
    deadline_t hold;  ///< First time the press may fire.
    deadline_t pulse;  ///< Time to release synthetic Guide.
  };
}  // namespace helios
