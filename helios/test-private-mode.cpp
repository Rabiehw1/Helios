// SPDX-License-Identifier: MIT
/** @file test-private-mode.cpp
 *  @brief Check negotiated private display selection. Real mode switches require --live.
 */
#include "private_mode.h"
#include <cstdio>
#include <cstring>

/** @brief Test exact matches, tie breaks, unsupported dimensions, and optional live rollback. */
int main(int argc, char **argv) {
  using namespace private_tv;
  Mode hd {1920,1080,60}, low {1280,720,30}, ultra {3840,2160,60};
  if (choose(ultra,{},hd).hz || choose(hd,{},low).hz ||
      choose(hd,{},hd) != hd || choose({1920,1080,50},{1920,1080,40},hd) != hd ||
      choose({1920,1080,50},hd,{1920,1080,90}) != hd ||
      choose({1920,1080,0},{},hd).hz || choose(hd,{},{1920,1080,0}).hz) return 1;
  std::puts("Mode selection tests passed");
  if (argc != 2 || std::strcmp(argv[1],"--live")) return 0;
  PhysicalPixels pixels;
  MONITORINFOEXW screen {};
  if (!locate(screen)) return 2;
  const auto original = read_mode(screen.szDevice);
  if (!original.hz) return 3;
  const Mode modes[] {low,hd,{1920,1080,120},{2560,1440,60},ultra,ultra,{1234,1111,60}};
  int result = 0;
  for (auto mode : modes) {
    Transition t;
    if (!t.match(mode)) { result = 4; break; }
    std::printf("%dx%d@%d -> %dx%d@%d changed=%d\n",mode.width,mode.height,mode.hz,
                t.after.width,t.after.height,t.after.hz,t.changed);
    std::fflush(stdout);
    if ((mode.width==1234 ? t.before : mode) != t.after || t.changed != (t.before != t.after)) {
      result = 5;
      break;
    }
    Sleep(1250);
  }
  if (!apply(screen.szDevice,original) || read_mode(screen.szDevice)!=original) return 6;
  std::puts("Restored the original virtual mode");
  return result;
}
