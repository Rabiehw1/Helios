/**
 * @file helios/tv_game.h
 * @brief Observe the selected library's current TV child in this Windows session.
 */
#pragma once
#include <windows.h>
#include <tlhelp32.h>
#include <atomic>
#include <chrono>
#include <memory>
#include <string>
#include <thread>

namespace helios::tv {
  using handle = std::unique_ptr<void, decltype(&CloseHandle)>;  ///< Owned process or token.
  inline std::atomic<DWORD> child_pid {0};  ///< Valid only while Arcadia advertises this live child.
  // Only the explicitly selected launcher can supply its own Power On audio.
  // This ID never authorizes application loopback or controller routing.
  inline std::atomic<DWORD> intro_pid {0};
  inline DWORD private_source() {
    const DWORD game = child_pid.load();
    return game ? game : intro_pid.load();
  }
  inline std::atomic<unsigned> rate {0};  ///< 5000 or 5994, zero for client pacing.

  /** @brief Return the selected launcher path from the broker, empty for explicit Desktop mode. */
  inline const std::wstring &launcher() {
    static const auto path = [] {
      wchar_t value[32768] {};
      const auto n = GetEnvironmentVariableW(L"HELIOS_TV_LAUNCHER", value, 32768);
      return n > 0 && n < 32768 ? std::wstring(value, n) : std::wstring();
    }();
    return path;
  }

  /** @brief Avoid exceeding Moonlight's negotiated frame rate, including fractional caps. */
  inline unsigned cadence(unsigned hint, unsigned client_x100) {
    return (hint == 5000 || hint == 5994) && hint <= client_x100 ? hint : 0;
  }

  /** @brief Compare the Windows users owning two processes. */
  inline bool same_user(HANDLE a, HANDLE b) {
    alignas(TOKEN_USER) BYTE left[sizeof(TOKEN_USER) + SECURITY_MAX_SID_SIZE] {};
    alignas(TOKEN_USER) BYTE right[sizeof(left)] {};
    auto read = [](HANDLE p, BYTE *data, DWORD size) {
      HANDLE t = nullptr;
      if (!OpenProcessToken(p, TOKEN_QUERY, &t)) return false;
      handle token(t, CloseHandle);
      DWORD used = 0;
      return GetTokenInformation(t, TokenUser, data, size, &used) != FALSE;
    };
    return read(a, left, sizeof(left)) && read(b, right, sizeof(right)) &&
           EqualSid(reinterpret_cast<TOKEN_USER *>(left)->User.Sid, reinterpret_cast<TOKEN_USER *>(right)->User.Sid);
  }

  /** @brief Confirm a live direct child relationship before any process audio capture. */
  inline bool direct_child(HANDLE parent, HANDLE child) {
    FILETIME a, b, end, kernel, user;
    if (!GetProcessTimes(parent, &a, &end, &kernel, &user) ||
        !GetProcessTimes(child, &b, &end, &kernel, &user) || CompareFileTime(&a, &b) > 0 ||
        !same_user(parent, child)) return false;
    auto snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return false;
    handle owner(snap, CloseHandle);
    PROCESSENTRY32W e {};
    e.dwSize = sizeof(e);
    for (BOOL ok = Process32FirstW(snap, &e); ok; ok = Process32NextW(snap, &e)) {
      if (e.th32ProcessID == GetProcessId(child)) return e.th32ParentProcessID == GetProcessId(parent);
    }
    return false;
  }

  /** @brief Cache only live process handles. Never trust a PID from a window alone. */
  struct selection {
    HWND window = nullptr;  ///< Arcadia SDL window.
    handle library {nullptr, CloseHandle};  ///< Validated launcher.
    handle game {nullptr, CloseHandle};  ///< Validated game.
    unsigned hint = 0;  ///< Advertised rate in hundredths of a frame per second.

    /** @brief Verify publisher, ancestry and process lifetimes for one candidate. */
    bool check(HWND w) {
      auto id = static_cast<DWORD>(reinterpret_cast<ULONG_PTR>(GetPropW(w, L"Arcadia.TV.Game.v1")));
      DWORD parent = 0;
      if (!id || !GetWindowThreadProcessId(w, &parent)) return false;
      if (window != w || GetProcessId(game.get()) != id || GetProcessId(library.get()) != parent) {
        constexpr auto access = PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE;
        handle app(OpenProcess(access, FALSE, parent), CloseHandle);
        handle child(OpenProcess(access, FALSE, id), CloseHandle);
        wchar_t path[32768];
        DWORD count = 32768;
        DWORD session = 0, other = 0;
        if (!app || !child || !QueryFullProcessImageNameW(app.get(), 0, path, &count) ||
            !ProcessIdToSessionId(parent, &session) || !ProcessIdToSessionId(id, &other) || session != other ||
            _wcsicmp(path, launcher().c_str()) || !direct_child(app.get(), child.get())) return false;
        library = std::move(app);
        game = std::move(child);
        window = w;
      }
      hint = static_cast<unsigned>(reinterpret_cast<ULONG_PTR>(GetPropW(w, L"Arcadia.TV.Rate.v1")));
      return WaitForSingleObject(library.get(), 0) == WAIT_TIMEOUT &&
             WaitForSingleObject(game.get(), 0) == WAIT_TIMEOUT;
    }

    /** @brief Resolve on a worker thread, away from real-time capture. */
    void refresh() {
      if (!window || !check(window)) {
        *this = selection {};
        EnumWindows([](HWND w, LPARAM p) -> BOOL {
          auto &target = *reinterpret_cast<selection *>(p);
          if (target.check(w)) return FALSE;
          if (target.window) target = selection {};
          return TRUE;
        }, reinterpret_cast<LPARAM>(this));
      }
      DWORD intro = 0;
      if (!game && !launcher().empty() && GetEnvironmentVariableW(L"HELIOS_PRIVATE_TV", nullptr, 0)) {
        EnumWindows([](HWND w, LPARAM param) -> BOOL {
          if (!GetPropW(w, L"Arcadia.TV.Intro.v1")) return TRUE;
          DWORD pid=0, session=0, other=0;
          if (!GetWindowThreadProcessId(w,&pid) || !ProcessIdToSessionId(pid,&session) ||
              !ProcessIdToSessionId(GetCurrentProcessId(),&other) || session!=other) return TRUE;
          handle app(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid),CloseHandle);
          wchar_t path[32768]{};
          DWORD len=32768;
          if (!app || !QueryFullProcessImageNameW(app.get(),0,path,&len) || _wcsicmp(path,launcher().c_str())) return TRUE;
          *reinterpret_cast<DWORD*>(param)=pid;
          return FALSE;
        },reinterpret_cast<LPARAM>(&intro));
      }
      intro_pid.store(intro);
      child_pid.store(game ? GetProcessId(game.get()) : 0);
      rate.store(game ? hint : 0);
    }
  };

  /** @brief Observe starts, returns, crashes and restarts without changing display settings. */
  inline void observe(std::stop_token stop) {
    if (launcher().empty()) return;
    selection current;
    while (!stop.stop_requested()) {
      current.refresh();
      std::this_thread::sleep_for(std::chrono::milliseconds(80));
    }
    intro_pid.store(0);
    child_pid.store(0);
    rate.store(0);
  }
}
