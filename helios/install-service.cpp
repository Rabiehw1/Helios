/** @file Native installer for Arcadia's Windows streaming service. */
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <aclapi.h>
#include <netfw.h>
#include <sddl.h>
#include <shlobj.h>
#include <objbase.h>

#include <filesystem>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

namespace {
  namespace fs = std::filesystem;
  constexpr auto service_name = L"ArcadiaHelios";
  constexpr auto product_name = L"Arcadia Helios";
  constexpr auto service_exe = L"helios-service.exe";
  constexpr auto host_exe = L"helios-host.exe";
  constexpr DWORD user_write = FILE_WRITE_DATA | FILE_APPEND_DATA | FILE_WRITE_EA |
    FILE_WRITE_ATTRIBUTES | FILE_DELETE_CHILD | DELETE | WRITE_DAC | WRITE_OWNER |
    GENERIC_WRITE | GENERIC_ALL;
  using service_handle = std::unique_ptr<std::remove_pointer_t<SC_HANDLE>, decltype(&CloseServiceHandle)>;
  using local_memory = std::unique_ptr<void, decltype(&LocalFree)>;

  /** @brief Print a Win32 failure as the process exit status and explanation. */
  void require(bool ok, const char *step, DWORD error = ERROR_SUCCESS) {
    if (!ok) {
      if (!error) error = GetLastError();
      throw std::runtime_error(std::string(step) + " (Windows error " + std::to_string(error) + ")");
    }
  }

  /** @brief Read an immutable file embedded in the installer. */
  std::string_view payload(unsigned id) {
    HRSRC resource = FindResourceW(nullptr, MAKEINTRESOURCEW(id), MAKEINTRESOURCEW(10));
    require(resource != nullptr, "Missing installer resource");
    HGLOBAL data = LoadResource(nullptr, resource);
    require(data != nullptr, "Read installer resource");
    return {static_cast<const char *>(LockResource(data)), SizeofResource(nullptr, resource)};
  }

  /** @brief Accept package-relative names with ordinary Windows file components. */
  bool safe_name(std::string_view name) {
    if (name.empty() || name.front() == '/' || name.back() == '/') {
      return false;
    }
    for (size_t start = 0; start < name.size();) {
      size_t slash = name.find('/', start);
      auto part = name.substr(start, slash == std::string_view::npos ? slash : slash - start);
      if (part.empty() || part.back() == '.' || part.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_.-") != part.npos) {
        return false;
      }
      if (slash == name.npos) {
        return true;
      }
      start = slash + 1;
    }
    return false;
  }

  /** @brief List the protected package's file names in resource order. */
  std::vector<std::string> files() {
    std::vector<std::string> names;
    std::istringstream list{std::string(payload(100))};
    for (std::string name; std::getline(list, name);) {
      if (!name.empty() && name.back() == '\r') {
        name.pop_back();
      }
      require(safe_name(name), "Invalid embedded file name", ERROR_BAD_FORMAT);
      require(!payload(101 + static_cast<unsigned>(names.size())).empty(), "Empty embedded file", ERROR_BAD_FORMAT);
      names.push_back(std::move(name));
    }
    require(!names.empty(), "Empty installer", ERROR_BAD_FORMAT);
    return names;
  }

  /** @brief Create a new file inside the administrator-controlled installation. */
  void write_file(const fs::path &path, std::string_view bytes) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    require(file != INVALID_HANDLE_VALUE, "Create installation file");
    DWORD written = 0;
    BOOL ok = WriteFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr);
    DWORD error = GetLastError();
    CloseHandle(file);
    require(ok && written == bytes.size(), "Write installation file", ok ? ERROR_WRITE_FAULT : error);
  }

  /** @brief Require an ordinary directory with a trusted owner and no unprivileged writers. */
  void check_directory(const fs::path &path, bool private_dir) {
    DWORD attrs = GetFileAttributesW(path.c_str());
    require(attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) &&
              !(attrs & FILE_ATTRIBUTE_REPARSE_POINT), "Unexpected installation directory", ERROR_ACCESS_DENIED);
    BYTE admins[SECURITY_MAX_SID_SIZE], system[SECURITY_MAX_SID_SIZE];
    DWORD admin_size = sizeof(admins), system_size = sizeof(system);
    require(CreateWellKnownSid(WinBuiltinAdministratorsSid, nullptr, admins, &admin_size) &&
              CreateWellKnownSid(WinLocalSystemSid, nullptr, system, &system_size), "Construct installer principals");
    auto trusted = [&](PSID sid) { return EqualSid(sid, admins) || EqualSid(sid, system); };
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    PSID owner = nullptr;
    PACL acl = nullptr;
    DWORD error = GetNamedSecurityInfoW(const_cast<wchar_t *>(path.c_str()), SE_FILE_OBJECT,
      OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION, &owner, nullptr, &acl, nullptr, &descriptor);
    local_memory memory(descriptor, LocalFree);
    require(error == ERROR_SUCCESS && owner && trusted(owner) && acl,
      "Untrusted installation directory owner or permissions", ERROR_ACCESS_DENIED);
    for (DWORD i = 0; i < acl->AceCount; ++i) {
      void *entry = nullptr;
      require(GetAce(acl, i, &entry), "Read installation permissions");
      auto *header = static_cast<ACE_HEADER *>(entry);
      if (header->AceType == ACCESS_DENIED_ACE_TYPE) {
        continue;
      }
      require(header->AceType == ACCESS_ALLOWED_ACE_TYPE, "Unsupported installation permissions", ERROR_ACCESS_DENIED);
      auto *ace = static_cast<ACCESS_ALLOWED_ACE *>(entry);
      require(trusted(&ace->SidStart) || (!private_dir && !(ace->Mask & user_write)),
        "Unprivileged access to installation directory", ERROR_ACCESS_DENIED);
    }
  }

  /** @brief Create a protected directory or validate one made by the previous installer. */
  void protected_directory(const fs::path &path, bool private_dir) {
    PSECURITY_DESCRIPTOR security = nullptr;
    const auto sddl = private_dir ? L"O:BAD:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)" :
      L"O:BAD:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)(A;OICI;GRGX;;;BU)";
    require(ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl, SDDL_REVISION_1, &security, nullptr),
      "Build service installation permissions");
    local_memory memory(security, LocalFree);
    SECURITY_ATTRIBUTES attrs{sizeof(attrs), security, FALSE};
    if (!CreateDirectoryW(path.c_str(), &attrs)) {
      require(GetLastError() == ERROR_ALREADY_EXISTS, "Create protected service directory");
    }
    check_directory(path, private_dir);
  }

  /** @brief Report the current administrator's account SID. */
  std::wstring account_sid() {
    HANDLE token = nullptr;
    require(OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token), "Read installer account");
    DWORD size = 0;
    GetTokenInformation(token, TokenUser, nullptr, 0, &size);
    std::vector<BYTE> bytes(size);
    BOOL ok = GetTokenInformation(token, TokenUser, bytes.data(), size, &size);
    DWORD error = GetLastError();
    CloseHandle(token);
    require(ok, "Read installer SID", error);
    wchar_t *sid = nullptr;
    require(ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER *>(bytes.data())->User.Sid, &sid), "Format installer SID");
    local_memory memory(sid, LocalFree);
    return sid;
  }

  /** @brief Read a short, non-reparse installation marker. */
  std::string small_file(const fs::path &path, DWORD limit = 4096) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
      FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    require(file != INVALID_HANDLE_VALUE, "Open protected installation metadata");
    BY_HANDLE_FILE_INFORMATION info{};
    std::string bytes(limit, '\0');
    DWORD done = 0;
    bool ok = GetFileInformationByHandle(file, &info) &&
      !(info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) &&
      !info.nFileSizeHigh && info.nFileSizeLow <= limit &&
      ReadFile(file, bytes.data(), info.nFileSizeLow, &done, nullptr) && done == info.nFileSizeLow;
    CloseHandle(file);
    require(ok, "Read protected installation metadata", ERROR_INVALID_DATA);
    bytes.resize(done);
    return bytes;
  }

  /** @brief Bring across a complete portable identity on the first service install. */
  void migrate_identity(const fs::path &profile) {
    wchar_t *path = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &path))) return;
    std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> memory(path, CoTaskMemFree);
    auto prior = fs::path(path) / product_name;
    DWORD attributes = GetFileAttributesW(prior.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES || !(attributes & FILE_ATTRIBUTE_DIRECTORY) ||
        (attributes & FILE_ATTRIBUTE_REPARSE_POINT)) return;
    const std::vector<std::wstring> names{L"private.pem", L"host.pem", L"helios-state.json"};
    for (const auto &name : names) if (!fs::is_regular_file(prior / name)) return;
    std::vector<std::string> contents;
    for (const auto &name : names) contents.push_back(small_file(prior / name, 1024 * 1024));
    size_t written = 0;
    try {
      for (; written < names.size(); ++written) write_file(profile / names[written], contents[written]);
    } catch (...) {
      for (size_t i = 0; i <= written; ++i) DeleteFileW((profile / names[i]).c_str());
      throw;
    }
  }

  /** @brief Read SCM's registered service configuration. */
  std::vector<BYTE> configuration(SC_HANDLE service) {
    DWORD size = 0;
    QueryServiceConfigW(service, nullptr, 0, &size);
    require(size > 0, "Locate service configuration");
    std::vector<BYTE> bytes(size);
    require(QueryServiceConfigW(service, reinterpret_cast<QUERY_SERVICE_CONFIGW *>(bytes.data()), size, &size),
      "Read service configuration");
    return bytes;
  }

  /** @brief Report the observable SCM state. */
  DWORD state(SC_HANDLE service) {
    SERVICE_STATUS value{};
    require(QueryServiceStatus(service, &value), "Read service state");
    return value.dwCurrentState;
  }

  /** @brief Wait for a service transition with a fixed time bound. */
  void wait_for(SC_HANDLE service, DWORD target) {
    auto deadline = GetTickCount64() + 20000;
    while (state(service) != target) {
      require(GetTickCount64() < deadline, "Wait for service", ERROR_TIMEOUT);
      Sleep(100);
    }
  }

  /** @brief Stop the installed supervisor and give it time to stop its children. */
  void stop(SC_HANDLE service) {
    if (state(service) == SERVICE_STOPPED) {
      return;
    }
    SERVICE_STATUS result{};
    if (!ControlService(service, SERVICE_CONTROL_STOP, &result)) {
      DWORD error = GetLastError();
      require(error == ERROR_SERVICE_NOT_ACTIVE || state(service) == SERVICE_STOP_PENDING, "Stop Helios", error);
    }
    wait_for(service, SERVICE_STOPPED);
  }

  /** @brief Start the supervisor, which restores the existing hosting preference. */
  void start(SC_HANDLE service) {
    require(StartServiceW(service, 0, nullptr) || GetLastError() == ERROR_SERVICE_ALREADY_RUNNING, "Start Helios");
    wait_for(service, SERVICE_RUNNING);
  }

  /** @brief Change only the service image, retaining the existing SCM settings. */
  void set_image(SC_HANDLE service, const std::wstring &image) {
    require(ChangeServiceConfigW(service, SERVICE_NO_CHANGE, SERVICE_NO_CHANGE, SERVICE_NO_CHANGE, image.c_str(),
      nullptr, nullptr, nullptr, nullptr, nullptr, nullptr), "Update service executable");
  }

  template<class T>
  struct release_interface {
    void operator()(T *p) const { if (p) p->Release(); }
  };
  template<class T> using com_ptr = std::unique_ptr<T, release_interface<T>>;
  using bstr = std::unique_ptr<wchar_t, decltype(&SysFreeString)>;

  /** @brief Locate only the Helios firewall rules that reference the old host binary. */
  std::vector<com_ptr<INetFwRule>> firewall_rules(const fs::path &old_host) {
    INetFwPolicy2 *raw_policy = nullptr;
    require(SUCCEEDED(CoCreateInstance(__uuidof(NetFwPolicy2), nullptr, CLSCTX_INPROC_SERVER,
      __uuidof(INetFwPolicy2), reinterpret_cast<void **>(&raw_policy))), "Open Windows Firewall policy", ERROR_ACCESS_DENIED);
    com_ptr<INetFwPolicy2> policy(raw_policy);
    INetFwRules *raw_rules = nullptr;
    require(SUCCEEDED(policy->get_Rules(&raw_rules)), "Read Windows Firewall rules", ERROR_ACCESS_DENIED);
    com_ptr<INetFwRules> rules(raw_rules);
    IUnknown *raw_enumerator = nullptr;
    require(SUCCEEDED(rules->get__NewEnum(&raw_enumerator)), "List Windows Firewall rules", ERROR_ACCESS_DENIED);
    com_ptr<IUnknown> unknown(raw_enumerator);
    IEnumVARIANT *raw_items = nullptr;
    require(SUCCEEDED(unknown->QueryInterface(IID_IEnumVARIANT, reinterpret_cast<void **>(&raw_items))),
      "Read Windows Firewall rule enumerator", ERROR_ACCESS_DENIED);
    com_ptr<IEnumVARIANT> items(raw_items);
    std::vector<com_ptr<INetFwRule>> found;
    VARIANT item{};
    HRESULT next;
    while ((next = items->Next(1, &item, nullptr)) == S_OK) {
      INetFwRule *raw_rule = nullptr;
      if (item.vt == VT_DISPATCH) {
        item.pdispVal->QueryInterface(__uuidof(INetFwRule), reinterpret_cast<void **>(&raw_rule));
      }
      VariantClear(&item);
      com_ptr<INetFwRule> rule(raw_rule);
      if (!rule) continue;
      BSTR group_value = nullptr, app_value = nullptr;
      rule->get_Grouping(&group_value);
      bstr group(group_value, SysFreeString);
      if (!group || std::wstring_view(group.get()) != product_name) continue;
      rule->get_ApplicationName(&app_value);
      bstr app(app_value, SysFreeString);
      if (app && _wcsicmp(app.get(), old_host.c_str()) == 0) {
        found.push_back(std::move(rule));
      }
    }
    require(next == S_FALSE, "Enumerate Windows Firewall rules", ERROR_ACCESS_DENIED);
    return found;
  }

  /** @brief Retarget an existing firewall rule without changing its scope. */
  void set_rule(INetFwRule *rule, const fs::path &host) {
    bstr name(SysAllocString(host.c_str()), SysFreeString);
    require(name && SUCCEEDED(rule->put_ApplicationName(name.get())), "Update Windows Firewall rule", ERROR_ACCESS_DENIED);
  }

  /** @brief Use the machine Program Files location rather than process environment variables. */
  fs::path program_files() {
    wchar_t *path = nullptr;
    require(SUCCEEDED(SHGetKnownFolderPath(FOLDERID_ProgramFilesX64, 0, nullptr, &path)),
      "Locate Program Files", ERROR_PATH_NOT_FOUND);
    std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> memory(path, CoTaskMemFree);
    return fs::path(path);
  }

  /** @brief Install a new private payload and restore the prior service on failure. */
  void install(const std::vector<std::string> &names) {
    service_handle scm(OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT | SC_MANAGER_CREATE_SERVICE), CloseServiceHandle);
    require(bool(scm), "Open Service Control Manager");
    constexpr DWORD service_access = SERVICE_QUERY_CONFIG | SERVICE_QUERY_STATUS | SERVICE_CHANGE_CONFIG |
      SERVICE_START | SERVICE_STOP | DELETE;
    service_handle svc(OpenServiceW(scm.get(), service_name, service_access), CloseServiceHandle);
    require(svc || GetLastError() == ERROR_SERVICE_DOES_NOT_EXIST, "Open Helios service");
    const bool existing = bool(svc);
    auto root = program_files() / product_name;
    protected_directory(root, false);
    auto private_root = root / L"private";
    protected_directory(private_root, true);
    auto owner_file = private_root / L"owner.txt";
    auto sid = account_sid();
    std::string owner(sid.begin(), sid.end());
    if (fs::exists(owner_file)) {
      auto saved = small_file(owner_file);
      saved.erase(saved.find_last_not_of("\r\n \t") + 1);
      require(saved == owner, "The service belongs to another Windows account", ERROR_ACCESS_DENIED);
    } else {
      require(!existing, "Missing service owner", ERROR_INVALID_DATA);
      write_file(owner_file, owner);
    }
    auto profile = private_root / sid;
    const bool new_profile = !fs::exists(profile);
    protected_directory(profile, true);
    if (!existing && new_profile) migrate_identity(profile);

    std::wstring previous_image;
    fs::path previous_folder;
    bool was_running = false;
    if (existing) {
      auto bytes = configuration(svc.get());
      auto *config = reinterpret_cast<QUERY_SERVICE_CONFIGW *>(bytes.data());
      previous_image = config->lpBinaryPathName;
      require(previous_image.size() > 2 && previous_image.front() == L'"' && previous_image.back() == L'"',
        "Unrecognized Helios service image", ERROR_INVALID_DATA);
      auto previous = fs::path(previous_image.substr(1, previous_image.size() - 2));
      previous_folder = previous.parent_path();
      auto folder_name = previous_folder.filename().wstring();
      require(_wcsicmp(previous.filename().c_str(), service_exe) == 0 &&
        _wcsicmp(previous_folder.parent_path().c_str(), root.c_str()) == 0 &&
        folder_name.starts_with(L"host-") && folder_name.find_first_not_of(L"0123456789abcdef", 5) == folder_name.npos,
        "Unrecognized Helios service image", ERROR_INVALID_DATA);
      check_directory(previous_folder, false);
      auto current_state = state(svc.get());
      require(current_state == SERVICE_RUNNING || current_state == SERVICE_STOPPED, "Helios is changing state", ERROR_BUSY);
      was_running = current_state == SERVICE_RUNNING;
    }

    auto old_host = previous_folder / host_exe;
    auto rules = existing ? firewall_rules(old_host) : std::vector<com_ptr<INetFwRule>>{};
    GUID id{};
    require(SUCCEEDED(CoCreateGuid(&id)), "Create versioned installation directory", ERROR_GEN_FAILURE);
    wchar_t guid[40]{};
    StringFromGUID2(id, guid, 40);
    std::wstring folder_name = L"host-";
    for (wchar_t letter : std::wstring_view(guid)) {
      if (letter >= L'A' && letter <= L'F') letter += L'a' - L'A';
      if ((letter >= L'a' && letter <= L'f') || (letter >= L'0' && letter <= L'9')) folder_name += letter;
    }
    auto folder = root / folder_name;
    require(CreateDirectoryW(folder.c_str(), nullptr), "Create versioned service directory");
    bool image_changed = false;
    bool stopping = false;
    size_t moved = 0;
    try {
      for (size_t i = 0; i < names.size(); ++i) {
        auto destination = folder / names[i];
        fs::create_directories(destination.parent_path());
        write_file(destination, payload(101 + static_cast<unsigned>(i)));
      }
      if (existing) {
        for (auto name : {L"arcadia-preview.txt", L"private-tv.flag"}) {
          auto marker = previous_folder / name;
          if (fs::exists(marker)) write_file(folder / name, small_file(marker));
        }
      }
      auto image = L"\"" + (folder / service_exe).wstring() + L"\"";
      if (existing) {
        stopping = was_running;
        stop(svc.get());
        set_image(svc.get(), image);
      } else {
        svc.reset(CreateServiceW(scm.get(), service_name, product_name, service_access, SERVICE_WIN32_OWN_PROCESS,
          SERVICE_AUTO_START, SERVICE_ERROR_NORMAL, image.c_str(), nullptr, nullptr, nullptr, nullptr, nullptr));
        require(bool(svc), "Register Helios service");
      }
      image_changed = true;
      for (const auto &rule : rules) {
        set_rule(rule.get(), folder / host_exe);
        ++moved;
      }
      if (!existing || was_running) start(svc.get());
    } catch (...) {
      bool restored = true;
      for (size_t i = 0; i < moved; ++i) {
        try { set_rule(rules[i].get(), old_host); } catch (...) { restored = false; }
      }
      try {
        if (image_changed) {
          stop(svc.get());
          if (existing) set_image(svc.get(), previous_image);
          else require(DeleteService(svc.get()), "Unregister failed installation");
        }
        if (existing && stopping) start(svc.get());
      } catch (...) {
        restored = false;
      }
      if (restored) {
        std::error_code ignored;
        fs::remove_all(folder, ignored);
      } else {
        throw std::runtime_error("Installation failed and Windows could not restore every prior setting");
      }
      throw;
    }
  }
}

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR command, int) {
  try {
    auto names = files();
    if (std::wstring_view(command) == L"--verify-package") return 0;
    require(std::wstring_view(command) == L"--install", "Unexpected installer arguments", ERROR_INVALID_PARAMETER);
    HRESULT initialized = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    require(SUCCEEDED(initialized), "Initialize the Windows installer", ERROR_GEN_FAILURE);
    struct com_cleanup { ~com_cleanup() { CoUninitialize(); } } com;
    install(names);
    return 0;
  } catch (const std::exception &error) {
    OutputDebugStringA(error.what());
    if (std::wstring_view(command) == L"--install") {
      MessageBoxA(nullptr, error.what(), "Arcadia Helios setup", MB_ICONERROR | MB_OK);
    }
    return 1;
  }
}
