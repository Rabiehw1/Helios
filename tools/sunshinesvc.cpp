/**
 * @file tools/sunshinesvc.cpp
 * @brief Handles launching Helios into user sessions as SYSTEM
 */
#define WIN32_LEAN_AND_MEAN
#include <format>
#include <string>
#include <Windows.h>
#include <WtsApi32.h>

// local includes
#include <filesystem>
#include <sddl.h>
#include <vector>

// PROC_THREAD_ATTRIBUTE_JOB_LIST is currently missing from MinGW headers
#ifndef PROC_THREAD_ATTRIBUTE_JOB_LIST
  #define PROC_THREAD_ATTRIBUTE_JOB_LIST ProcThreadAttributeValue(13, FALSE, TRUE, FALSE)
#endif

SERVICE_STATUS_HANDLE service_status_handle;
SERVICE_STATUS service_status;
HANDLE stop_event;
HANDLE session_change_event;

constexpr auto SERVICE_NAME = HELIOS_SERVICE;

/// @brief Forward Windows service and console changes to the supervisor thread.
DWORD WINAPI HandlerEx(DWORD dwControl, DWORD dwEventType, LPVOID lpEventData, LPVOID lpContext) {
  switch (dwControl) {
    case SERVICE_CONTROL_INTERROGATE:
      return NO_ERROR;

    case SERVICE_CONTROL_SESSIONCHANGE:
      // If a new session connects to the console, restart Helios
      // to allow it to spawn inside the new console session.
      if (dwEventType == WTS_CONSOLE_CONNECT || dwEventType == WTS_CONSOLE_DISCONNECT ||
          dwEventType == WTS_SESSION_LOGOFF || dwEventType == WTS_SESSION_LOGON) {
        SetEvent(session_change_event);
      }
      return NO_ERROR;

    case SERVICE_CONTROL_PRESHUTDOWN:
      // The system is shutting down
    case SERVICE_CONTROL_STOP:
      // Let SCM know we're stopping in up to 30 seconds
      service_status.dwCurrentState = SERVICE_STOP_PENDING;
      service_status.dwControlsAccepted = 0;
      service_status.dwWaitHint = 30 * 1000;
      SetServiceStatus(service_status_handle, &service_status);

      // Trigger ServiceMain() to start cleanup
      SetEvent(stop_event);
      return NO_ERROR;

    default:
      return ERROR_CALL_NOT_IMPLEMENTED;
  }
}

/// @brief Keep both the broker and host tied to the lifetime of this session.
HANDLE CreateJobObjectForChildProcess() {
  HANDLE job_handle = CreateJobObjectW(nullptr, nullptr);
  if (!job_handle) {
    return nullptr;
  }

  JOBOBJECT_EXTENDED_LIMIT_INFORMATION job_limit_info = {};

  // Kill Helios when the final job object handle is closed (which will happen if we terminate unexpectedly).
  // This ensures we don't leave an orphaned Helios running with an inherited handle to our log file.
  job_limit_info.BasicLimitInformation.LimitFlags |= JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;

  // Allow Helios to use CREATE_BREAKAWAY_FROM_JOB when spawning processes to ensure they can to live beyond
  // the lifetime of the service. This avoids unexpected user data loss if we crash or are killed.
  job_limit_info.BasicLimitInformation.LimitFlags |= JOB_OBJECT_LIMIT_BREAKAWAY_OK;

  if (!SetInformationJobObject(job_handle, JobObjectExtendedLimitInformation, &job_limit_info, sizeof(job_limit_info))) {
    CloseHandle(job_handle);
    return nullptr;
  }

  return job_handle;
}

/// @brief Allocate the atomic job assignment for an interactive session.
LPPROC_THREAD_ATTRIBUTE_LIST AllocateProcThreadAttributeList(DWORD attribute_count) {
  SIZE_T size;
  InitializeProcThreadAttributeList(nullptr, attribute_count, 0, &size);

  auto list = (LPPROC_THREAD_ATTRIBUTE_LIST) HeapAlloc(GetProcessHeap(), 0, size);
  if (list == nullptr) {
    return nullptr;
  }

  if (!InitializeProcThreadAttributeList(list, attribute_count, 0, &size)) {
    HeapFree(GetProcessHeap(), 0, list);
    return nullptr;
  }

  return list;
}

/// @brief Use the Sunshine capture identity on the active console desktop only.
HANDLE DuplicateTokenForSession(DWORD console_session_id) {
  HANDLE current_token;
  if (!OpenProcessToken(GetCurrentProcess(), TOKEN_DUPLICATE, &current_token)) {
    return nullptr;
  }

  // Duplicate our own LocalSystem token
  HANDLE new_token;
  if (!DuplicateTokenEx(current_token, TOKEN_ALL_ACCESS, nullptr, SecurityImpersonation, TokenPrimary, &new_token)) {
    CloseHandle(current_token);
    return nullptr;
  }

  CloseHandle(current_token);

  // Change the duplicated token to the console session ID
  if (!SetTokenInformation(new_token, TokenSessionId, &console_session_id, sizeof(console_session_id))) {
    CloseHandle(new_token);
    return nullptr;
  }

  return new_token;
}

/// @brief Resolve the signed-in local console identity, including account changes in the same session.
std::wstring console_sid(DWORD session) {
  HANDLE user = nullptr;
  std::wstring result;
  if (session != 0xFFFFFFFF && WTSQueryUserToken(session, &user)) {
    DWORD bytes = 0;
    GetTokenInformation(user, TokenUser, nullptr, 0, &bytes);
    std::vector<BYTE> buffer(bytes);
    LPWSTR sid = nullptr;
    if (GetTokenInformation(user, TokenUser, buffer.data(), bytes, &bytes) &&
        ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER *>(buffer.data())->User.Sid, &sid)) {
      result = sid;
      LocalFree(sid);
    }
    CloseHandle(user);
  }
  return result;
}

/// @brief Run the fixed broker from the protected installation, never a command from a pipe.
void manage_session(DWORD session, const std::wstring &sid) {
  HANDLE token = DuplicateTokenForSession(session);
  HANDLE job = CreateJobObjectForChildProcess();
  HANDLE quit = CreateEventW(nullptr, TRUE, FALSE, nullptr);
  auto attributes = AllocateProcThreadAttributeList(1);
  if (token && job && quit && attributes &&
      UpdateProcThreadAttribute(attributes, 0, PROC_THREAD_ATTRIBUTE_JOB_LIST, &job, sizeof(job), nullptr, nullptr)) {
    STARTUPINFOEXW startup {};
    startup.StartupInfo.cb = sizeof(startup);
    wchar_t desktop[] = L"winsta0\\default";
    startup.StartupInfo.lpDesktop = desktop;
    startup.lpAttributeList = attributes;
    PROCESS_INFORMATION info {};
    const auto exe = (std::filesystem::current_path() / HELIOS_BROKER).wstring();
    // The broker opens the supervisor's process for SYNCHRONIZE. A separate
    // stop event is duplicated after creation, as handles cannot be inherited across sessions.
    auto command = L"\"" + exe + L"\" --broker " + sid + L" " + std::to_wstring(GetCurrentProcessId()) +
                   L" " + std::to_wstring(reinterpret_cast<uintptr_t>(quit));
    if (CreateProcessAsUserW(token, exe.c_str(), command.data(), nullptr, nullptr, FALSE,
                             CREATE_NO_WINDOW | EXTENDED_STARTUPINFO_PRESENT, nullptr, nullptr,
                             &startup.StartupInfo, &info)) {
      CloseHandle(info.hThread);
      HANDLE wait[] = {stop_event, info.hProcess, session_change_event};
      for (;;) {
        const DWORD reason = WaitForMultipleObjects(3, wait, FALSE, 3000);
        if (reason == WAIT_OBJECT_0 + 1) {
          break;
        }
        if ((reason == WAIT_TIMEOUT || reason == WAIT_OBJECT_0 + 2) &&
            WTSGetActiveConsoleSessionId() == session && console_sid(session) == sid) {
          continue;
        }
        SetEvent(quit);
        WaitForSingleObject(info.hProcess, 18000);
        break;
      }
      CloseHandle(info.hProcess);
    }
  }
  if (attributes) {
    DeleteProcThreadAttributeList(attributes);
    HeapFree(GetProcessHeap(), 0, attributes);
  }
  if (job) CloseHandle(job);
  if (quit) CloseHandle(quit);
  if (token) CloseHandle(token);
}

/// @brief Quiesce on logoff, service stop or Windows shutdown. A lock keeps the same owner.
void WINAPI ServiceMain(DWORD, LPSTR *) {
  stop_event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
  session_change_event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
  if (!stop_event || !session_change_event) return;
  service_status_handle = RegisterServiceCtrlHandlerExA(SERVICE_NAME, HandlerEx, nullptr);
  if (!service_status_handle) return;
  service_status.dwServiceType = SERVICE_WIN32_OWN_PROCESS;
  service_status.dwControlsAccepted = SERVICE_ACCEPT_STOP | SERVICE_ACCEPT_PRESHUTDOWN | SERVICE_ACCEPT_SESSIONCHANGE;
  service_status.dwCurrentState = SERVICE_RUNNING;
  SetServiceStatus(service_status_handle, &service_status);
  do {
    const DWORD session = WTSGetActiveConsoleSessionId();
    const auto sid = console_sid(session);
    if (!sid.empty()) manage_session(session, sid);
  } while (WaitForSingleObject(stop_event, 2000) == WAIT_TIMEOUT);
  service_status.dwCurrentState = SERVICE_STOPPED;
  service_status.dwControlsAccepted = 0;
  SetServiceStatus(service_status_handle, &service_status);
}

/// @brief Service control manager entry point. Direct console launches do not start the host.
int main() {
  SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_APPLICATION_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
  wchar_t path[32768];
  const auto n = GetModuleFileNameW(nullptr, path, _countof(path));
  if (!n || n >= _countof(path) || !SetCurrentDirectoryW(std::filesystem::path(path).parent_path().c_str())) return 1;
  SERVICE_TABLE_ENTRYA entries[] = {{const_cast<char *>(SERVICE_NAME), ServiceMain}, {nullptr, nullptr}};
  return StartServiceCtrlDispatcherA(entries) ? 0 : static_cast<int>(GetLastError());
}
