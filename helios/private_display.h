// SPDX-License-Identifier: MIT
/** @file private_display.h
 *  @brief Identify the dedicated extended Windows display without relying on numbering.
 */
#pragma once
#include <windows.h>

namespace private_tv {
  /** @brief Accept exactly one non-primary virtual adapter with no overlap or clones. */
  inline bool locate(MONITORINFOEXW &result) {
    struct scan {
      MONITORINFOEXW *target;
      int found;
    } state {&result, 0};
    EnumDisplayMonitors(nullptr, nullptr, [](HMONITOR m, HDC, LPRECT, LPARAM l) -> BOOL {
      MONITORINFOEXW info {};
      info.cbSize = sizeof(info);
      if (!GetMonitorInfoW(m, &info) || (info.dwFlags & MONITORINFOF_PRIMARY)) return TRUE;
      DISPLAY_DEVICEW dev {};
      dev.cb = sizeof(dev);
      for (DWORD i=0; EnumDisplayDevicesW(nullptr, i, &dev, 0); ++i) {
        if (!_wcsicmp(dev.DeviceName,info.szDevice) && !_wcsicmp(dev.DeviceString,L"Virtual Display Driver")
            && (dev.StateFlags & DISPLAY_DEVICE_ATTACHED_TO_DESKTOP)) {
          auto &s = *reinterpret_cast<scan *>(l);
          *s.target = info;
          ++s.found;
        }
      }
      return TRUE;
    }, reinterpret_cast<LPARAM>(&state));
    if (state.found != 1) return false;
    return EnumDisplayMonitors(nullptr, nullptr, [](HMONITOR m, HDC, LPRECT r, LPARAM l) -> BOOL {
      auto &target = *reinterpret_cast<MONITORINFOEXW *>(l);
      MONITORINFOEXW info {};
      info.cbSize = sizeof(info);
      RECT overlap;
      return GetMonitorInfoW(m, &info) && (!_wcsicmp(info.szDevice, target.szDevice) ||
        !IntersectRect(&overlap, r, &target.rcMonitor));
    }, reinterpret_cast<LPARAM>(&result)) != FALSE;
  }
}
