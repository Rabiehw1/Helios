// SPDX-License-Identifier: MIT
/** @file private_mode.h
 *  @brief Apply Moonlight's negotiated stream mode only to the private TV monitor.
 */
#pragma once
#include "private_display.h"
#include <cstdlib>

namespace private_tv {
  /** @brief Compare monitor bounds in physical pixels, even across Windows DPI changes. */
  struct PhysicalPixels {
    DPI_AWARENESS_CONTEXT previous = SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    ~PhysicalPixels() { if (previous) SetThreadDpiAwarenessContext(previous); }
  };

  /** @brief A mode supported by the dedicated driver. Zero indicates no match. */
  struct Mode {
    int width {}, height {}, hz {};
    bool operator==(const Mode &) const = default;
  };

  /** @brief Prefer the closest refresh at the exact requested size, breaking ties upward. */
  inline Mode choose(Mode target, Mode best, Mode candidate) {
    if (target.hz <= 0 || target.hz > 1000 || target.width <= 0 || target.height <= 0 ||
        candidate.width != target.width || candidate.height != target.height ||
        candidate.hz < 10 || candidate.hz > 1000) return best;
    auto a = std::abs(candidate.hz - target.hz);
    auto b = std::abs(best.hz - target.hz);
    return !best.hz || a < b || (a == b && candidate.hz > best.hz) ? candidate : best;
  }

  /** @brief Read the driver's active mode or an enumerated progressive RGB mode. */
  inline Mode read_mode(const wchar_t *name, DWORD index = ENUM_CURRENT_SETTINGS) {
    DEVMODEW m {};
    m.dmSize = sizeof(m);
    if (!EnumDisplaySettingsW(name, index, &m)) return {};
    return {int(m.dmPelsWidth), int(m.dmPelsHeight),
            m.dmBitsPerPel == 32 && !(m.dmDisplayFlags & DM_INTERLACED) ? int(m.dmDisplayFrequency) : 0};
  }

  /** @brief Reject any proposed expansion over a physical screen before changing Windows. */
  inline bool fits(const MONITORINFOEXW &info, Mode m) {
    struct Check { RECT rect; const wchar_t *name; };
    Check check {{info.rcMonitor.left,info.rcMonitor.top,info.rcMonitor.left+m.width,
                  info.rcMonitor.top+m.height},info.szDevice};
    return EnumDisplayMonitors(nullptr,nullptr,[](HMONITOR monitor,HDC,LPRECT r,LPARAM arg)->BOOL {
      const auto &c = *reinterpret_cast<Check *>(arg);
      MONITORINFOEXW other {};
      other.cbSize = sizeof(other);
      RECT overlap;
      return GetMonitorInfoW(monitor,&other) && (!_wcsicmp(c.name,other.szDevice) ||
             !IntersectRect(&overlap,r,&c.rect));
    },reinterpret_cast<LPARAM>(&check)) != FALSE;
  }

  /** @brief Use a temporary, per-device change. Never write the registry or set a primary. */
  inline bool apply(const wchar_t *device, Mode m) {
    MONITORINFOEXW current {};
    if (!locate(current) || _wcsicmp(device,current.szDevice) || !fits(current,m)) return false;
    DEVMODEW dm {};
    dm.dmSize = sizeof(dm);
    dm.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT | DM_DISPLAYFREQUENCY | DM_BITSPERPEL;
    dm.dmPelsWidth = m.width;
    dm.dmPelsHeight = m.height;
    dm.dmDisplayFrequency = m.hz;
    dm.dmBitsPerPel = 32;
    if (ChangeDisplaySettingsExW(device,&dm,nullptr,CDS_TEST,nullptr) != DISP_CHANGE_SUCCESSFUL ||
        !locate(current) || _wcsicmp(device,current.szDevice) || !fits(current,m)) return false;
    return ChangeDisplaySettingsExW(device,&dm,nullptr,0,nullptr) == DISP_CHANGE_SUCCESSFUL;
  }

  /** @brief Keep the previous virtual mode available for rollback if session creation fails. */
  struct Transition {
    MONITORINFOEXW screen {};
    Mode before {}, after {};
    bool changed {};

    /** @brief Restore only the original virtual display, and only if this request changed it. */
    void rollback() {
      PhysicalPixels pixels;
      if (changed) {
        apply(screen.szDevice,before);
        changed = false;
      }
    }

    /** @brief Return the actual display mode, retaining the old mode for unsupported sizes. */
    bool match(Mode requested) {
      PhysicalPixels pixels;
      if (!locate(screen)) return false;
      before = after = read_mode(screen.szDevice);
      if (!before.hz) return false;
      if (before == requested) return true;
      Mode best {};
      for (DWORD i=0; ; ++i) {
        auto candidate = read_mode(screen.szDevice,i);
        if (!candidate.width) break;
        best = choose(requested,best,candidate);
      }
      if (!best.hz || best == before || !apply(screen.szDevice,best)) return true;
      changed = true;
      for (int attempt=0; attempt<30; ++attempt) {
        MONITORINFOEXW now {};
        if (locate(now) && !_wcsicmp(now.szDevice,screen.szDevice) &&
            now.rcMonitor.right-now.rcMonitor.left == best.width &&
            now.rcMonitor.bottom-now.rcMonitor.top == best.height &&
            read_mode(screen.szDevice) == best) {
          after = best;
          return true;
        }
        Sleep(20);
      }
      rollback();
      return locate(screen) && read_mode(screen.szDevice) == before;
    }
  };
}
