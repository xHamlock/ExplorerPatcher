// Implementation of the Windhawk API subset used by the "Refined Quick Settings and Sound" mod,
// backed by ExplorerPatcher infrastructure (SlimDetours, registry settings, PDB symbols).
// x64 only.
#include <windows.h>
#include "hooking.h"
#include "windhawk_utils.h"

#include <dbghelp.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <urlmon.h>

#include <cstdarg>
#include <cstdio>
#include <cstdint>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#pragma comment(lib, "dbghelp.lib")
#pragma comment(lib, "urlmon.lib")

namespace {

HMODULE g_self = nullptr;

const WCHAR kSettingsKey[] = L"Software\\ExplorerPatcher\\SoundPanel";
const WCHAR kStateKey[] = L"Software\\ExplorerPatcher\\SoundPanelState";
const WCHAR kSymCacheKey[] = L"Software\\ExplorerPatcher\\SoundPanelSymCache2";

bool ReadDword(PCWSTR subkey, PCWSTR name, DWORD *out) {
  DWORD size = sizeof(DWORD);
  return RegGetValueW(HKEY_CURRENT_USER, subkey, name, RRF_RT_REG_DWORD, nullptr, out, &size) ==
         ERROR_SUCCESS;
}

const std::wstring &DataDir() {
  static std::wstring dir = [] {
    std::wstring result;
    PWSTR local = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &local)) && local) {
      result = std::wstring(local) + L"\\ExplorerPatcher\\SoundPanel";
      SHCreateDirectoryExW(nullptr, result.c_str(), nullptr);
    }
    CoTaskMemFree(local);
    return result;
  }();
  return dir;
}

// ---------------------------------------------------------------- logging

SRWLOCK g_logLock = SRWLOCK_INIT;
HANDLE g_logFile = INVALID_HANDLE_VALUE;
bool g_logInit = false;
bool g_logEnabled = true;
DWORD g_logBytes = 0;

void LogInitLocked() {
  g_logInit = true;
  DWORD enabled = 0; // set the DWORD DebugLog = 1 under HKCU\Software\ExplorerPatcher\SoundPanel
  ReadDword(kSettingsKey, L"DebugLog", &enabled);
  g_logEnabled = enabled != 0;
  if (!g_logEnabled || DataDir().empty())
    return;
  WCHAR exe[MAX_PATH];
  GetModuleFileNameW(nullptr, exe, MAX_PATH);
  std::wstring path = DataDir() + L"\\log_" + PathFindFileNameW(exe) + L".txt";
  g_logFile = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                          CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
}

} // namespace

void SoundPanelShim_SetModule(HMODULE module) { g_self = module; }

void Wh_Log(PCWSTR format, ...) {
  WCHAR text[1536];
  va_list args;
  va_start(args, format);
  _vsnwprintf_s(text, _countof(text), _TRUNCATE, format, args);
  va_end(args);
  OutputDebugStringW((std::wstring(L"[SoundPanel] ") + text + L"\n").c_str());

  AcquireSRWLockExclusive(&g_logLock);
  if (!g_logInit)
    LogInitLocked();
  if (g_logFile != INVALID_HANDLE_VALUE && g_logBytes < 2 * 1024 * 1024) {
    SYSTEMTIME st;
    GetLocalTime(&st);
    WCHAR line[1700];
    int n = _snwprintf_s(line, _countof(line), _TRUNCATE, L"%02u:%02u:%02u.%03u [%lu] %s\r\n",
                         st.wHour, st.wMinute, st.wSecond, st.wMilliseconds, GetCurrentThreadId(),
                         text);
    if (n > 0) {
      char utf8[4096];
      int bytes = WideCharToMultiByte(CP_UTF8, 0, line, n, utf8, sizeof(utf8), nullptr, nullptr);
      DWORD written = 0;
      if (bytes > 0 && WriteFile(g_logFile, utf8, (DWORD)bytes, &written, nullptr))
        g_logBytes += written;
    }
  }
  ReleaseSRWLockExclusive(&g_logLock);
}

// ---------------------------------------------------------------- settings

namespace {

struct SettingDef {
  PCWSTR path;
  PCWSTR reg;
  int kind; // 0 = int, 1 = enum index -> string, 2 = int rendered as string
  int def;
  std::vector<PCWSTR> options;
};

const SettingDef kSettings[] = {
#include "SoundPanelSettings.inc"
};

const SettingDef *FindSetting(PCWSTR path) {
  for (auto &s : kSettings)
    if (!wcscmp(s.path, path))
      return &s;
  return nullptr;
}

std::wstring HiddenApp(size_t index) {
  WCHAR buffer[4096];
  DWORD size = sizeof(buffer);
  if (RegGetValueW(HKEY_CURRENT_USER, kSettingsKey, L"HiddenApplications", RRF_RT_REG_SZ, nullptr,
                   buffer, &size) != ERROR_SUCCESS)
    return {};
  std::vector<std::wstring> items;
  std::wstring current;
  auto flush = [&] {
    size_t b = current.find_first_not_of(L" \t\r");
    size_t e = current.find_last_not_of(L" \t\r");
    if (b != std::wstring::npos)
      items.push_back(current.substr(b, e - b + 1));
    current.clear();
  };
  for (WCHAR *p = buffer; *p; ++p) {
    if (*p == L';' || *p == L',' || *p == L'\n')
      flush();
    else
      current.push_back(*p);
  }
  flush();
  return index < items.size() ? items[index] : std::wstring();
}

} // namespace

int Wh_GetIntSetting(PCWSTR valueName, ...) {
  auto *def = FindSetting(valueName);
  if (!def)
    return 0;
  DWORD value;
  if (ReadDword(kSettingsKey, def->reg, &value))
    return (int)value;
  return def->def;
}

WindhawkUtils::StringSetting WindhawkUtils::StringSetting::make(PCWSTR valueName, ...) {
  WCHAR key[512];
  va_list args;
  va_start(args, valueName);
  _vsnwprintf_s(key, _countof(key), _TRUNCATE, valueName, args);
  va_end(args);

  static const WCHAR hiddenPrefix[] = L"sound.hiddenApplications[";
  if (!wcsncmp(key, hiddenPrefix, _countof(hiddenPrefix) - 1))
    return StringSetting(HiddenApp((size_t)_wtoi(key + _countof(hiddenPrefix) - 1)));

  auto *def = FindSetting(key);
  if (!def)
    return StringSetting(std::wstring());
  DWORD value;
  int index = ReadDword(kSettingsKey, def->reg, &value) ? (int)value : def->def;
  if (def->kind == 1) {
    if (index < 0 || index >= (int)def->options.size())
      index = def->def;
    return StringSetting(std::wstring(def->options[index]));
  }
  return StringSetting(std::to_wstring(index));
}

int Wh_GetIntValue(PCWSTR valueName, int defaultValue) {
  DWORD value;
  return ReadDword(kStateKey, valueName, &value) ? (int)value : defaultValue;
}

BOOL Wh_SetIntValue(PCWSTR valueName, int value) {
  DWORD data = (DWORD)value;
  return RegSetKeyValueW(HKEY_CURRENT_USER, kStateKey, valueName, REG_DWORD, &data,
                         sizeof(data)) == ERROR_SUCCESS;
}

// ---------------------------------------------------------------- hooks

namespace {
struct PendingHook {
  void *target;
  void *hook;
  void **original;
};
std::mutex g_hookLock;
std::vector<PendingHook> g_pending;
} // namespace

BOOL Wh_SetFunctionHook(void *targetFunction, void *hookFunction, void **originalFunction) {
  if (!targetFunction || !hookFunction || !originalFunction)
    return FALSE;
  std::lock_guard<std::mutex> lock(g_hookLock);
  *originalFunction = targetFunction;
  g_pending.push_back({targetFunction, hookFunction, originalFunction});
  return TRUE;
}

BOOL Wh_ApplyHookOperations() {
  std::lock_guard<std::mutex> lock(g_hookLock);
  if (g_pending.empty())
    return TRUE;
  HRESULT hr = SlimDetoursTransactionBegin();
  if (FAILED(hr)) {
    Wh_Log(L"SlimDetoursTransactionBegin failed: 0x%08X", (unsigned)hr);
    g_pending.clear();
    return FALSE;
  }
  size_t attached = 0, failed = 0;
  for (auto &hook : g_pending) {
    hr = SlimDetoursAttach(hook.original, hook.hook);
    if (FAILED(hr)) {
      Wh_Log(L"SlimDetoursAttach(%p) failed: 0x%08X", hook.target, (unsigned)hr);
      ++failed;
    } else {
      ++attached;
    }
  }
  // Commit whatever attached, like Windhawk, which does not roll everything back for one miss.
  hr = SlimDetoursTransactionCommit();
  Wh_Log(L"Hooks: %zu attached, %zu failed, commit 0x%08X", attached, failed, (unsigned)hr);
  g_pending.clear();
  return (FAILED(hr) || failed) ? FALSE : TRUE;
}

// ---------------------------------------------------------------- symbols

namespace {

constexpr DWORD kUnknown = 0xFFFFFFFFu; // not resolved yet / not in the cache
constexpr DWORD kAbsent = 0xFFFFFFFEu;  // cached: the PDB does not contain it

struct CodeViewInfo {
  bool ok = false;
  GUID guid{};
  DWORD age = 0;
  std::wstring pdbName;
  std::wstring moduleKey; // moduleName_timestamp_size, identifies the exact binary
};

CodeViewInfo ReadCodeView(HMODULE module) {
  CodeViewInfo info;
  auto base = reinterpret_cast<BYTE *>(module);
  auto dos = reinterpret_cast<PIMAGE_DOS_HEADER>(base);
  if (dos->e_magic != IMAGE_DOS_SIGNATURE)
    return info;
  auto nt = reinterpret_cast<PIMAGE_NT_HEADERS>(base + dos->e_lfanew);
  if (nt->Signature != IMAGE_NT_SIGNATURE)
    return info;

  WCHAR path[MAX_PATH];
  GetModuleFileNameW(module, path, MAX_PATH);
  std::wstring name = PathFindFileNameW(path);
  for (auto &c : name)
    c = (WCHAR)towlower(c);
  WCHAR key[300];
  swprintf_s(key, L"%s_%08X_%X", name.c_str(), nt->FileHeader.TimeDateStamp,
             nt->OptionalHeader.SizeOfImage);
  info.moduleKey = key;

  auto &dd = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_DEBUG];
  if (!dd.VirtualAddress)
    return info;
  auto dir = reinterpret_cast<PIMAGE_DEBUG_DIRECTORY>(base + dd.VirtualAddress);
  for (DWORD i = 0; i < dd.Size / sizeof(IMAGE_DEBUG_DIRECTORY); ++i) {
    if (dir[i].Type != IMAGE_DEBUG_TYPE_CODEVIEW || !dir[i].AddressOfRawData)
      continue;
    struct RSDS {
      DWORD signature;
      GUID guid;
      DWORD age;
      char name[1];
    };
    auto rsds = reinterpret_cast<RSDS *>(base + dir[i].AddressOfRawData);
    if (rsds->signature != 0x53445352) // 'RSDS'
      continue;
    std::string pdb = rsds->name;
    size_t slash = pdb.find_last_of("\\/");
    if (slash != std::string::npos)
      pdb = pdb.substr(slash + 1);
    info.pdbName.assign(pdb.begin(), pdb.end());
    info.guid = rsds->guid;
    info.age = rsds->age;
    info.ok = !info.pdbName.empty();
    break;
  }
  return info;
}

std::wstring NameHash(const std::wstring &name) {
  uint64_t hash = 1469598103934665603ull;
  for (WCHAR c : name) {
    hash ^= (uint64_t)c;
    hash *= 1099511628211ull;
  }
  WCHAR buffer[20];
  swprintf_s(buffer, L"%016llX", (unsigned long long)hash);
  return buffer;
}

std::wstring CacheKeyPath(const CodeViewInfo &cv) {
  return std::wstring(kSymCacheKey) + L"\\" + cv.moduleKey;
}

bool EnsurePdb(const CodeViewInfo &cv, std::wstring &outPath) {
  const auto &root = DataDir();
  if (root.empty())
    return false;
  const GUID &g = cv.guid;
  WCHAR id[64];
  swprintf_s(id, L"%08X%04X%04X%02X%02X%02X%02X%02X%02X%02X%02X%X", g.Data1, g.Data2, g.Data3,
             g.Data4[0], g.Data4[1], g.Data4[2], g.Data4[3], g.Data4[4], g.Data4[5], g.Data4[6],
             g.Data4[7], cv.age);
  std::wstring dir = root + L"\\symbols\\" + cv.pdbName + L"\\" + id;
  outPath = dir + L"\\" + cv.pdbName;
  if (GetFileAttributesW(outPath.c_str()) != INVALID_FILE_ATTRIBUTES)
    return true;
  SHCreateDirectoryExW(nullptr, dir.c_str(), nullptr);
  std::wstring url =
      L"https://msdl.microsoft.com/download/symbols/" + cv.pdbName + L"/" + id + L"/" + cv.pdbName;
  std::wstring tmp = outPath + L".tmp";
  DeleteFileW(tmp.c_str());
  Wh_Log(L"Downloading symbols: %s", url.c_str());
  HRESULT hr = URLDownloadToFileW(nullptr, url.c_str(), tmp.c_str(), 0, nullptr);
  if (FAILED(hr)) {
    Wh_Log(L"Symbol download failed: 0x%08X", (unsigned)hr);
    DeleteFileW(tmp.c_str());
    return false;
  }
  if (!MoveFileExW(tmp.c_str(), outPath.c_str(), MOVEFILE_REPLACE_EXISTING)) {
    Wh_Log(L"Could not store the PDB: %u", GetLastError());
    return false;
  }
  return true;
}

// Windhawk names symbols as the 64-bit undecorator prints them without "__ptr64" and with
// slightly different spacing, so both sides are compared in a normalised form.
std::wstring NormalizeName(const WCHAR *name) {
  std::wstring result;
  for (const WCHAR *p = name; *p; ++p) {
    if (*p == L' ' || *p == L'\t')
      continue;
    if (*p == L'_' && !wcsncmp(p, L"__ptr64", 7)) {
      p += 6;
      continue;
    }
    result.push_back(*p);
  }
  return result;
}

struct EnumContext {
  std::unordered_map<std::wstring, DWORD> *wanted;
  std::unordered_map<std::wstring, std::wstring> *index; // normalised -> original name
  size_t remaining;
  DWORD64 base;
  size_t scanned;
};

BOOL CALLBACK EnumSymbol(PSYMBOL_INFOW info, ULONG, PVOID param) {
  auto *ctx = static_cast<EnumContext *>(param);
  ++ctx->scanned;
  WCHAR undecorated[2048];
  const WCHAR *name = info->Name;
  if (name[0] == L'?') {
    if (UnDecorateSymbolNameW(name, undecorated, _countof(undecorated), UNDNAME_COMPLETE))
      name = undecorated;
  }
  auto found = ctx->index->find(NormalizeName(name));
  if (found == ctx->index->end())
    return TRUE;
  auto it = ctx->wanted->find(found->second);
  if (it != ctx->wanted->end() && it->second == kUnknown) {
    it->second = (DWORD)(info->Address - ctx->base);
    if (--ctx->remaining == 0)
      return FALSE;
  }
  return TRUE;
}

std::mutex g_dbgHelpLock;

bool ResolveFromPdb(const std::wstring &pdbPath, std::unordered_map<std::wstring, DWORD> &wanted) {
  std::lock_guard<std::mutex> lock(g_dbgHelpLock);
  const HANDLE process = reinterpret_cast<HANDLE>(static_cast<ULONG_PTR>(0x53504E4C));
  DWORD oldOptions = SymGetOptions();
  SymSetOptions((oldOptions & ~(SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS)) |
                SYMOPT_IGNORE_NT_SYMPATH);
  bool ok = false;
  if (SymInitializeW(process, nullptr, FALSE)) {
    const DWORD64 base = 0x10000000;
    DWORD64 loaded = SymLoadModuleExW(process, nullptr, pdbPath.c_str(), nullptr, base, 0x7fffffff,
                                      nullptr, 0);
    if (loaded) {
      std::unordered_map<std::wstring, std::wstring> index;
      EnumContext ctx{&wanted, &index, 0, loaded, 0};
      for (auto &kv : wanted) {
        if (kv.second == kUnknown) {
          ++ctx.remaining;
          index.emplace(NormalizeName(kv.first.c_str()), kv.first);
        }
      }
      SymEnumSymbolsW(process, loaded, L"*", EnumSymbol, &ctx);
      Wh_Log(L"PDB scanned: %zu symbols, %zu of the requested ones still unresolved", ctx.scanned,
             ctx.remaining);
      SymUnloadModule64(process, loaded);
      ok = true;
    } else {
      Wh_Log(L"SymLoadModuleExW failed: %u", GetLastError());
    }
    SymCleanup(process);
  } else {
    Wh_Log(L"SymInitializeW failed: %u", GetLastError());
  }
  SymSetOptions(oldOptions);
  return ok;
}

} // namespace

bool WindhawkUtils::HookSymbols(HMODULE module, const SYMBOL_HOOK *hooks, size_t count) {
  if (!module || !hooks)
    return false;
  CodeViewInfo cv = ReadCodeView(module);
  if (cv.moduleKey.empty()) {
    Wh_Log(L"HookSymbols: unreadable PE header");
    return false;
  }
  const std::wstring cachePath = CacheKeyPath(cv);

  std::unordered_map<std::wstring, DWORD> resolved;
  size_t missing = 0;
  for (size_t i = 0; i < count; ++i) {
    for (PCWSTR sym : hooks[i].symbols) {
      if (resolved.count(sym))
        continue;
      DWORD rva;
      if (ReadDword(cachePath.c_str(), NameHash(sym).c_str(), &rva)) {
        resolved[sym] = rva;
      } else {
        resolved[sym] = kUnknown;
        ++missing;
      }
    }
  }

  if (missing) {
    Wh_Log(L"HookSymbols: %zu symbol(s) of %s not cached, reading PDB", missing,
           cv.moduleKey.c_str());
    std::wstring pdbPath;
    if (cv.ok && EnsurePdb(cv, pdbPath)) {
      std::unordered_map<std::wstring, DWORD> wanted;
      for (auto &kv : resolved)
        if (kv.second == kUnknown)
          wanted[kv.first] = kUnknown;
      if (ResolveFromPdb(pdbPath, wanted)) {
        for (auto &kv : wanted) {
          DWORD value = kv.second == kUnknown ? kAbsent : kv.second;
          resolved[kv.first] = value;
          RegSetKeyValueW(HKEY_CURRENT_USER, cachePath.c_str(), NameHash(kv.first).c_str(),
                          REG_DWORD, &value, sizeof(value));
        }
      }
    } else {
      Wh_Log(L"HookSymbols: PDB for %s unavailable", cv.moduleKey.c_str());
    }
  }

  bool allOk = true;
  auto *moduleBase = reinterpret_cast<BYTE *>(module);
  for (size_t i = 0; i < count; ++i) {
    DWORD rva = kAbsent;
    PCWSTR found = nullptr;
    for (PCWSTR sym : hooks[i].symbols) {
      auto it = resolved.find(sym);
      if (it != resolved.end() && it->second < kAbsent) {
        rva = it->second;
        found = sym;
        break;
      }
    }
    if (!found) {
      if (!hooks[i].optional) {
        Wh_Log(L"HookSymbols: symbol not found: %s",
               hooks[i].symbols.empty() ? L"(none)" : hooks[i].symbols.front());
        allOk = false;
      }
      continue;
    }
    void *address = moduleBase + rva;
    if (hooks[i].hookFunction) {
      if (!Wh_SetFunctionHook(address, hooks[i].hookFunction,
                              reinterpret_cast<void **>(hooks[i].pOriginalFunction))) {
        allOk = false;
      }
    } else if (hooks[i].pOriginalFunction) {
      *reinterpret_cast<void **>(hooks[i].pOriginalFunction) = address;
    }
  }
  return allOk;
}

// ---------------------------------------------------------------- subclassing from any thread

namespace {

struct SubclassRequest {
  HWND window;
  WindhawkUtils::WH_WINDOW_SUBCLASS_PROC_T proc;
  DWORD_PTR data;
  bool add;
  BOOL result;
};

UINT RequestMessage() {
  static UINT message = RegisterWindowMessageW(L"ExplorerPatcher.SoundPanel.SubclassRequest.1");
  return message;
}

LRESULT CALLBACK SubclassTrampoline(HWND window, UINT message, WPARAM wParam, LPARAM lParam,
                                    UINT_PTR id, DWORD_PTR data) {
  return reinterpret_cast<WindhawkUtils::WH_WINDOW_SUBCLASS_PROC_T>(id)(window, message, wParam,
                                                                         lParam, data);
}

LRESULT CALLBACK SubclassRequestHook(int code, WPARAM wParam, LPARAM lParam) {
  if (code == HC_ACTION) {
    auto *msg = reinterpret_cast<CWPSTRUCT *>(lParam);
    if (msg->message == RequestMessage() && msg->lParam) {
      auto *request = reinterpret_cast<SubclassRequest *>(msg->lParam);
      request->result =
          request->add ? SetWindowSubclass(request->window, SubclassTrampoline,
                                           reinterpret_cast<UINT_PTR>(request->proc), request->data)
                       : RemoveWindowSubclass(request->window, SubclassTrampoline,
                                              reinterpret_cast<UINT_PTR>(request->proc));
    }
  }
  return CallNextHookEx(nullptr, code, wParam, lParam);
}

BOOL RunSubclassRequest(SubclassRequest &request) {
  DWORD threadId = GetWindowThreadProcessId(request.window, nullptr);
  if (!threadId)
    return FALSE;
  if (threadId == GetCurrentThreadId()) {
    return request.add ? SetWindowSubclass(request.window, SubclassTrampoline,
                                           reinterpret_cast<UINT_PTR>(request.proc), request.data)
                       : RemoveWindowSubclass(request.window, SubclassTrampoline,
                                              reinterpret_cast<UINT_PTR>(request.proc));
  }
  HHOOK hook = SetWindowsHookExW(WH_CALLWNDPROC, SubclassRequestHook, g_self, threadId);
  if (!hook)
    return FALSE;
  request.result = FALSE;
  DWORD_PTR ignored = 0;
  SendMessageTimeoutW(request.window, RequestMessage(), 0, reinterpret_cast<LPARAM>(&request),
                      SMTO_ABORTIFHUNG | SMTO_BLOCK, 3000, &ignored);
  UnhookWindowsHookEx(hook);
  return request.result;
}

} // namespace

BOOL WindhawkUtils::SetWindowSubclassFromAnyThread(HWND window, WH_WINDOW_SUBCLASS_PROC_T proc,
                                                   DWORD_PTR data) {
  SubclassRequest request{window, proc, data, true, FALSE};
  return RunSubclassRequest(request);
}

BOOL WindhawkUtils::RemoveWindowSubclassFromAnyThread(HWND window, WH_WINDOW_SUBCLASS_PROC_T proc) {
  SubclassRequest request{window, proc, 0, false, FALSE};
  return RunSubclassRequest(request);
}
