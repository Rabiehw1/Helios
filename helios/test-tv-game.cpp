/**
 * @file helios/test-tv-game.cpp
 * @brief Exercise a real hidden launcher and local process loopback, without Moonlight.
 */
#include "tv_game.h"
#include "process_audio.h"
#include <mmsystem.h>
#include <cmath>
#include <cstdio>
#include <string>

#define CHECK(x) do { if (!(x)) { std::printf("Failed line %d %s\n", __LINE__, #x); return 1; } } while (false)

namespace {
  /** @brief Play two seconds of a quiet synthetic tone with no volume changes. */
  int tone(int frequency) {
    WAVEFORMATEX fmt {WAVE_FORMAT_PCM, 2, 48000, 192000, 4, 16, 0};
    HWAVEOUT device {};
    CHECK(waveOutOpen(&device, WAVE_MAPPER, &fmt, 0, 0, CALLBACK_NULL) == MMSYSERR_NOERROR);
    std::vector<short> pcm(2 * 48000 * 2);
    for (size_t i = 0; i < pcm.size(); ++i)
      pcm[i] = static_cast<short>(220 * std::sin(6.28318530718 * (i / 2) * frequency / 48000.0));
    WAVEHDR hdr {};
    hdr.lpData = reinterpret_cast<LPSTR>(pcm.data());
    hdr.dwBufferLength = static_cast<DWORD>(pcm.size() * sizeof(short));
    CHECK(waveOutPrepareHeader(device, &hdr, sizeof(hdr)) == 0);
    CHECK(waveOutWrite(device, &hdr, sizeof(hdr)) == 0);
    Sleep(2150);
    waveOutReset(device);
    waveOutUnprepareHeader(device, &hdr, sizeof(hdr));
    waveOutClose(device);
    return 0;
  }

  /** @brief Magnitude of one 10 ms front-left sample at a known test frequency. */
  double band(const std::vector<float> &block, int hz, unsigned channels) {
    double x = 0, y = 0;
    for (size_t i = 0; i < block.size(); i += channels) {
      auto phase = 6.28318530718 * (i / channels) * hz / 48000.0;
      x += block[i] * std::sin(phase);
      y += block[i] * std::cos(phase);
    }
    return std::hypot(x, y);
  }
}

/** @brief Run the service-side observer against a real immediate child. */
int main(int argc, char **argv) {
  using namespace helios::tv;
  if (argc == 2 && std::string(argv[1]) == "--observe") {
    CHECK(!launcher().empty());
    selection current;
    DWORD pid = 0;
    bool ntsc = false;
    auto until = GetTickCount64() + 8000;
    while (GetTickCount64() < until) {
      current.refresh();
      if (child_pid.load() && rate.load() == 5000) pid = child_pid.load();
      if (pid && pid == child_pid.load() && rate.load() == 5994) ntsc = true;
      if (ntsc && !child_pid.load() && !rate.load()) {
        std::puts("Arcadia HWND handoff, PAL, NTSC and library reset passed");
        return 0;
      }
      Sleep(25);
    }
    return 2;
  }
  if (argc == 2) {
    Sleep(500);
    if (std::string(argv[1]) == "idle") return 0;
    return tone(std::atoi(argv[1]));
  }
  CHECK(cadence(5000, 6000) == 5000 && cadence(5994, 5994) == 5994);
  CHECK(!cadence(5994, 5000) && !cadence(5000, 3000) && !cadence(5555, 6000));
  CHECK(SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED)));
  wchar_t path[32768];
  CHECK(GetModuleFileNameW(nullptr, path, 32768));
  CHECK(SetEnvironmentVariableW(L"HELIOS_TV_LAUNCHER", path));
  auto w = CreateWindowW(L"STATIC", L"test", WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, nullptr, nullptr);
  CHECK(w);
  selection watch;
  CHECK(!watch.check(w));
  CHECK(SetPropW(w, L"Arcadia.TV.Intro.v1", reinterpret_cast<HANDLE>(1)));
  watch.refresh();
  CHECK(!private_source());
  CHECK(SetEnvironmentVariableW(L"HELIOS_PRIVATE_TV", L"1"));
  watch.refresh();
  CHECK(private_source() == GetCurrentProcessId() && !child_pid.load());
  RemovePropW(w, L"Arcadia.TV.Intro.v1");
  watch.refresh();
  CHECK(!private_source());
  CHECK(SetEnvironmentVariableW(L"HELIOS_PRIVATE_TV", nullptr));
  auto publish = [w](DWORD pid) {
    SetPropW(w, L"Arcadia.TV.Rate.v1", reinterpret_cast<HANDLE>(5000));
    SetPropW(w, L"Arcadia.TV.Game.v1", reinterpret_cast<HANDLE>(static_cast<ULONG_PTR>(pid)));
  };
  publish(GetCurrentProcessId());
  CHECK(!watch.check(w));
  auto start = [&](const wchar_t *arg) {
    STARTUPINFOW si {};
    si.cb = sizeof(si);
    PROCESS_INFORMATION proc {};
    std::wstring cmd = std::wstring(L"\"") + path + L"\" " + arg;
    if (CreateProcessW(path, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &proc)) {
      CloseHandle(proc.hThread);
      CloseHandle(proc.hProcess);
    }
    return proc.dwProcessId;
  };
  const bool audio = argc == 3 && std::string(argv[1]) == "--audio";
  auto pid = start(audio ? L"700" : L"idle");
  CHECK(pid);
  publish(pid);
  watch.refresh();
  CHECK(child_pid.load() == pid && rate.load() == 5000);
  if (audio) {
    CHECK(start(L"1300"));
    game_audio stream;
    unsigned channels = std::atoi(argv[2]);
    auto hr = stream.open(pid, channels);
    std::printf("WASAPI %u channels 0x%08lx\n", channels, hr);
    CHECK(SUCCEEDED(hr));
    std::vector<float> frame(480 * channels);
    double wanted = 0, other = 0;
    auto until = GetTickCount64() + 2000;
    while (GetTickCount64() < until) {
      CHECK(SUCCEEDED(stream.read(frame)));
      wanted += band(frame, 700, channels);
      other += band(frame, 1300, channels);
    }
    std::printf("700 Hz %.5f, sibling 1300 Hz %.5f\n", wanted, other);
    CHECK(wanted > 0.001 && wanted > 20 * other);
    stream.close();
  }
  CHECK(WaitForSingleObject(watch.game.get(), 4000) == WAIT_OBJECT_0);
  watch.refresh();
  CHECK(!child_pid.load() && !rate.load());
  RemovePropW(w, L"Arcadia.TV.Game.v1");
  RemovePropW(w, L"Arcadia.TV.Rate.v1");
  DestroyWindow(w);
  CoUninitialize();
  std::puts("TV selection, ancestry, timing and exit passed");
}
