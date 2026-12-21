/**
 * @file helios/test-display.cpp
 * @brief Check the capture selector against the real Windows monitor layout without grabbing pixels.
 */
#include "display.h"

#include <algorithm>
#include <cstdio>
#include <vector>

/**
 * @brief Exercise selection with real DXGI output descriptors in both enumeration orders.
 * @return Zero if automatic selection always matches the Windows primary and pinned outputs still work.
 */
int main() {
  IDXGIFactory1 *factory {};
  if (FAILED(CreateDXGIFactory1(IID_IDXGIFactory1, reinterpret_cast<void **>(&factory)))) {
    return 1;
  }
  std::vector<DXGI_OUTPUT_DESC> outputs;
  IDXGIAdapter1 *adapter {};
  for (UINT i = 0; factory->EnumAdapters1(i, &adapter) == S_OK; ++i) {
    IDXGIOutput *output {};
    for (UINT j = 0; adapter->EnumOutputs(j, &output) == S_OK; ++j) {
      DXGI_OUTPUT_DESC desc {};
      if (SUCCEEDED(output->GetDesc(&desc)) && desc.AttachedToDesktop) {
        outputs.push_back(desc);
      }
      output->Release();
    }
    adapter->Release();
  }
  factory->Release();
  if (outputs.empty()) {
    return 2;
  }

  POINT origin {};
  auto primary = MonitorFromPoint(origin, MONITOR_DEFAULTTONULL);
  if (!primary) {
    return 3;
  }
  for (int pass = 0; pass < 2; ++pass) {
    auto chosen = std::find_if(outputs.begin(), outputs.end(), [](const auto &desc) {
      return helios::matches_output(desc, true);
    });
    if (chosen == outputs.end() || chosen->Monitor != primary) {
      return 4;
    }
    std::printf("Order %d: %zu attached, selected %ls at %ld,%ld\n", pass, outputs.size(),
                chosen->DeviceName, chosen->DesktopCoordinates.left, chosen->DesktopCoordinates.top);
    for (const auto &desc : outputs) {
      if (helios::matches_output(desc, true, L"stale") != (desc.Monitor == primary) ||
          !helios::matches_output(desc, false, desc.DeviceName) ||
          helios::matches_output(desc, false, L"other")) {
        return 5;
      }
    }
    std::reverse(outputs.begin(), outputs.end());
  }

  auto unavailable = outputs.front();
  unavailable.Monitor = nullptr;
  if (helios::matches_output(unavailable, true)) {
    return 6;
  }
  unavailable.AttachedToDesktop = FALSE;
  if (helios::matches_output(unavailable, false)) {
    return 7;
  }
  SetEnvironmentVariableW(L"HELIOS_PRIVATE_TV", L"1");
  MONITORINFOEXW tv {};
  const bool ready = private_tv::locate(tv);
  unsigned accepted = 0;
  for (const auto &desc : outputs) {
    bool selected = helios::matches_output(desc, true);
    if (selected != helios::matches_output(desc, false, desc.DeviceName)) return 8;
    if (selected) {
      if (!ready || desc.Monitor == primary || _wcsicmp(tv.szDevice, desc.DeviceName)) return 9;
      ++accepted;
    }
  }
  std::printf("Private display ready=%d accepted=%u\n", int(ready), accepted);
  return accepted == unsigned(ready) ? 0 : 10;
}
