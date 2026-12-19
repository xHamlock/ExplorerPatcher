// Glue that runs the Windhawk mod inside explorer.exe and ShellHost.exe (x64 only).
// - explorer.exe: EP_SoundPanel_Start() is called by EP's own initialisation.
// - ShellHost.exe: a thread-targeted WH_GETMESSAGE hook loads this DLL into it; the hook proc
//   starts the mod there. A small watcher thread in explorer.exe keeps ShellHost injected.
#include <windows.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <tlhelp32.h>

#include <atomic>
#include <string>
#include <unordered_map>

#include "SoundPanel.h"
#include "windhawk_utils.h"

namespace {

HMODULE g_self = nullptr;
std::atomic<bool> g_started{false};
const WCHAR kSettingsKey[] = L"Software\\ExplorerPatcher\\SoundPanel";

bool IsDisabled() {
  DWORD value = 0, size = sizeof(value);
  return RegGetValueW(HKEY_CURRENT_USER, kSettingsKey, L"Disabled", RRF_RT_REG_DWORD, nullptr,
                      &value, &size) == ERROR_SUCCESS &&
         value != 0;
}

DWORD WINAPI SettingsWatcher(LPVOID) {
  HKEY key = nullptr;
  if (RegCreateKeyExW(HKEY_CURRENT_USER, kSettingsKey, 0, nullptr, 0, KEY_NOTIFY | KEY_READ, nullptr,
                      &key, nullptr) != ERROR_SUCCESS)
    return 0;
  HANDLE changed = CreateEventW(nullptr, FALSE, FALSE, nullptr);
  while (changed &&
         RegNotifyChangeKeyValue(key, FALSE, REG_NOTIFY_CHANGE_LAST_SET, changed, TRUE) ==
             ERROR_SUCCESS &&
         WaitForSingleObject(changed, INFINITE) == WAIT_OBJECT_0) {
    Sleep(150); // let a burst of writes settle
    try {
      Wh_ModSettingsChanged();
    } catch (...) {
      Wh_Log(L"Wh_ModSettingsChanged threw");
    }
  }
  return 0;
}

void RunMod() {
  try {
    Wh_Log(L"Starting the mod (build %hs %hs)", __DATE__, __TIME__);
    BOOL ok = Wh_ModInit();
    Wh_Log(L"Wh_ModInit returned %d", ok);
    if (ok) {
      // Windhawk applies the hooks queued in Wh_ModInit as soon as it returns; the mod relies on it.
      BOOL applied = Wh_ApplyHookOperations();
      Wh_Log(L"Hooks applied after init: %d", applied);
      Wh_ModAfterInit();
      HANDLE watcher = CreateThread(nullptr, 0, SettingsWatcher, nullptr, 0, nullptr);
      if (watcher)
        CloseHandle(watcher);
    }
  } catch (...) {
    Wh_Log(L"The mod threw during startup");
  }
}

// ------------------------------------------------------------ ShellHost.exe side

bool ProcessIs(HANDLE process, PCWSTR name) {
  WCHAR path[MAX_PATH];
  DWORD size = _countof(path);
  return QueryFullProcessImageNameW(process, 0, path, &size) &&
         !_wcsicmp(PathFindFileNameW(path), name);
}

DWORD WINAPI HostThread(LPVOID) {
  WCHAR name[64];
  swprintf_s(name, L"Local\\EP.SoundPanel.Host.%lu", GetCurrentProcessId());
  CreateEventW(nullptr, TRUE, FALSE, name); // marks this process as injected; never closed
  if (IsDisabled())
    return 0;
  RunMod();
  return 0;
}

} // namespace

extern "C" __declspec(dllexport) LRESULT CALLBACK EP_SoundPanel_HostHookProc(int code, WPARAM wParam,
                                                                           LPARAM lParam) {
  static std::atomic<bool> once{false};
  if (!once.exchange(true) && ProcessIs(GetCurrentProcess(), L"ShellHost.exe")) {
    HMODULE self = nullptr;
    // Without FROM_ADDRESS|UNCHANGED_REFCOUNT the reference count rises: the DLL stays loaded
    // after the hook is removed.
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
                       reinterpret_cast<LPCWSTR>(&EP_SoundPanel_HostHookProc), &self);
    g_self = self;
    SoundPanelShim_SetModule(self);
    HANDLE thread = CreateThread(nullptr, 0, HostThread, nullptr, 0, nullptr);
    if (thread)
      CloseHandle(thread);
  }
  return CallNextHookEx(nullptr, code, wParam, lParam);
}

namespace {

// ------------------------------------------------------------ explorer.exe side

struct EnumContext {
  std::unordered_map<DWORD, DWORD> *hosts; // pid -> thread that owns a window
  std::unordered_map<DWORD, bool> *known;  // pid -> is ShellHost.exe
};

BOOL CALLBACK EnumWindowsProc(HWND window, LPARAM param) {
  auto *ctx = reinterpret_cast<EnumContext *>(param);
  DWORD pid = 0;
  DWORD tid = GetWindowThreadProcessId(window, &pid);
  if (!pid || !tid || pid == GetCurrentProcessId() || ctx->hosts->count(pid))
    return TRUE;
  auto known = ctx->known->find(pid);
  if (known == ctx->known->end()) {
    bool isHost = false;
    if (HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)) {
      isHost = ProcessIs(process, L"ShellHost.exe");
      CloseHandle(process);
    }
    known = ctx->known->emplace(pid, isHost).first;
  }
  if (known->second)
    (*ctx->hosts)[pid] = tid;
  return TRUE;
}

bool HostInjected(DWORD pid) {
  WCHAR name[64];
  swprintf_s(name, L"Local\\EP.SoundPanel.Host.%lu", pid);
  if (HANDLE event = OpenEventW(SYNCHRONIZE, FALSE, name)) {
    CloseHandle(event);
    return true;
  }
  return false;
}

HMODULE InjectionModule() {
  WCHAR path[MAX_PATH];
  if (!GetModuleFileNameW(g_self, path, _countof(path)))
    return g_self;
  if (_wcsicmp(PathFindFileNameW(path), L"dxgi.dll"))
    return g_self;
  // EP's copy that is loaded as dxgi.dll cannot be loaded again into another process under the
  // same file name next to the system one, so use the regular installed copy.
  PWSTR roaming = nullptr;
  HMODULE module = g_self;
  if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &roaming)) && roaming) {
    std::wstring file = std::wstring(roaming) + L"\\ExplorerPatcher\\ExplorerPatcher.amd64.dll";
    if (GetFileAttributesW(file.c_str()) != INVALID_FILE_ATTRIBUTES) {
      if (HMODULE loaded = LoadLibraryW(file.c_str()))
        module = loaded;
    }
  }
  CoTaskMemFree(roaming);
  return module;
}

bool InjectHost(HOOKPROC proc, HMODULE module, DWORD pid, DWORD tid) {
  HHOOK hook = SetWindowsHookExW(WH_GETMESSAGE, proc, module, tid);
  if (!hook) {
    Wh_Log(L"ShellHost %lu: SetWindowsHookEx failed: %u", pid, GetLastError());
    return false;
  }
  PostThreadMessageW(tid, WM_NULL, 0, 0);
  bool done = false;
  for (int i = 0; i < 50 && !done; ++i) {
    Sleep(100);
    PostThreadMessageW(tid, WM_NULL, 0, 0);
    done = HostInjected(pid);
  }
  UnhookWindowsHookEx(hook);
  Wh_Log(L"ShellHost %lu: injection %s", pid, done ? L"succeeded" : L"timed out");
  return done;
}

// A ShellHost.exe that was injected by an earlier explorer.exe session (or an older build of this
// DLL) keeps running its old, pinned copy of the code. Restart it once at start-up: Windows
// brings ShellHost back by itself and the new copy is injected into the fresh process.
void RestartInjectedHosts() {
  HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
  if (snapshot == INVALID_HANDLE_VALUE)
    return;
  DWORD session = 0, mySession = 0;
  ProcessIdToSessionId(GetCurrentProcessId(), &mySession);
  PROCESSENTRY32W entry{sizeof(entry)};
  for (BOOL ok = Process32FirstW(snapshot, &entry); ok; ok = Process32NextW(snapshot, &entry)) {
    if (_wcsicmp(entry.szExeFile, L"ShellHost.exe"))
      continue;
    if (!ProcessIdToSessionId(entry.th32ProcessID, &session) || session != mySession)
      continue;
    if (!HostInjected(entry.th32ProcessID))
      continue;
    if (HANDLE process = OpenProcess(PROCESS_TERMINATE, FALSE, entry.th32ProcessID)) {
      Wh_Log(L"Restarting stale ShellHost %lu", entry.th32ProcessID);
      TerminateProcess(process, 0);
      CloseHandle(process);
    }
  }
  CloseHandle(snapshot);
}

DWORD WINAPI ExplorerThread(LPVOID) {
  RestartInjectedHosts();
  RunMod();
  EP_SoundPanel_StartCcButton();

  HMODULE module = InjectionModule();
  HOOKPROC proc = module ? reinterpret_cast<HOOKPROC>(GetProcAddress(module, "EP_SoundPanel_HostHookProc"))
                         : nullptr;
  if (!proc) {
    Wh_Log(L"ShellHost injection unavailable (no hook proc)");
    return 0;
  }

  std::unordered_map<DWORD, bool> known;
  std::unordered_map<DWORD, int> attempts;
  for (;;) {
    std::unordered_map<DWORD, DWORD> hosts;
    EnumContext ctx{&hosts, &known};
    EnumWindows(EnumWindowsProc, reinterpret_cast<LPARAM>(&ctx));
    bool allInjected = !hosts.empty();
    for (auto &host : hosts) {
      if (HostInjected(host.first))
        continue;
      allInjected = false;
      int &tries = attempts[host.first];
      if (tries >= 3)
        continue;
      ++tries;
      InjectHost(proc, module, host.first, host.second);
    }
    // Forget processes that are gone so recycled PIDs are re-examined.
    for (auto it = known.begin(); it != known.end();) {
      HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, it->first);
      if (!process) {
        attempts.erase(it->first);
        it = known.erase(it);
      } else {
        CloseHandle(process);
        ++it;
      }
    }
    // Fast while a ShellHost still waits for injection, relaxed once everything is in place.
    Sleep(allInjected ? 3000 : 700);
  }
}

} // namespace

extern "C" void EP_SoundPanel_Start(HMODULE self) {
  if (g_started.exchange(true))
    return;
  if (IsDisabled())
    return;
  g_self = self;
  SoundPanelShim_SetModule(self);
  HANDLE thread = CreateThread(nullptr, 0, ExplorerThread, nullptr, 0, nullptr);
  if (thread)
    CloseHandle(thread);
}
