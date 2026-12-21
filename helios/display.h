/**
 * @file helios/display.h
 * @brief Match Windows capture outputs to the display used by the Arcadia TV window.
 */
#pragma once

#include <string_view>
#include <windows.h>
#include <dxgi.h>
#include "private_display.h"

namespace helios {
  /**
   * @brief Select the primary monitor for automatic capture, independent of DXGI ordering.
   * @param desc Current DXGI snapshot of the output being considered.
   * @param automatic Whether the player left the capture output unspecified.
   * @param selected Resolved display name when opening an explicitly configured output.
   * @return True for a suitable attached monitor. Never substitute a secondary desktop
   *         if the primary is temporarily unavailable during a TV resolution change.
   */
  inline bool matches_output(const DXGI_OUTPUT_DESC &desc, bool automatic, std::wstring_view selected = {}) {
    if (!desc.AttachedToDesktop) {
      return false;
    }
    if (GetEnvironmentVariableW(L"HELIOS_PRIVATE_TV", nullptr, 0)) {
      MONITORINFOEXW tv {};
      return private_tv::locate(tv) && !_wcsicmp(tv.szDevice, desc.DeviceName);
    }
    if (!automatic) {
      return selected.empty() || selected == desc.DeviceName;
    }

    // A new output snapshot is taken after a display mode change. Do not reuse a stale name.
    MONITORINFO info {};
    info.cbSize = sizeof(info);
    return desc.Monitor && GetMonitorInfoW(desc.Monitor, &info) && (info.dwFlags & MONITORINFOF_PRIMARY);
  }
}  // namespace helios
