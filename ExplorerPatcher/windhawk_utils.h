// Minimal emulation of the Windhawk mod API, so that the "Refined Quick Settings and Sound"
// mod can run inside ExplorerPatcher. Declarations only: the implementation is SoundPanelShim.cpp.
#pragma once
#include <windows.h>
#include <commctrl.h>
#include <cstddef>
#include <initializer_list>
#include <string>
#include <vector>

#pragma comment(lib, "runtimeobject.lib")
#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "iphlpapi.lib")
#pragma comment(lib, "powrprof.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "oleaut32.lib")
#pragma comment(lib, "uuid.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "shell32.lib")

void Wh_Log(PCWSTR format, ...);
int Wh_GetIntSetting(PCWSTR valueName, ...);
int Wh_GetIntValue(PCWSTR valueName, int defaultValue);
BOOL Wh_SetIntValue(PCWSTR valueName, int value);
BOOL Wh_SetFunctionHook(void *targetFunction, void *hookFunction, void **originalFunction);
BOOL Wh_ApplyHookOperations();

// Mod entry points (defined by the mod itself).
BOOL Wh_ModInit();
void Wh_ModAfterInit();
void Wh_ModBeforeUninit();
void Wh_ModUninit();
void Wh_ModSettingsChanged();

namespace WindhawkUtils {

class StringSetting {
public:
  static StringSetting make(PCWSTR valueName, ...);
  PCWSTR get() const { return value_.c_str(); }
  StringSetting(StringSetting &&) = default;
  StringSetting &operator=(StringSetting &&) = default;
  StringSetting(const StringSetting &) = delete;
  StringSetting &operator=(const StringSetting &) = delete;

private:
  explicit StringSetting(std::wstring value) : value_(std::move(value)) {}
  std::wstring value_;
};

template <typename FUNC_T>
inline bool SetFunctionHook(FUNC_T targetFunction, FUNC_T hookFunction, FUNC_T *originalFunction) {
  return Wh_SetFunctionHook(reinterpret_cast<void *>(targetFunction),
                            reinterpret_cast<void *>(hookFunction),
                            reinterpret_cast<void **>(originalFunction)) != FALSE;
}

struct SYMBOL_HOOK {
  std::vector<PCWSTR> symbols;
  void *pOriginalFunction;
  void *hookFunction;
  bool optional;

  template <typename P, typename H = std::nullptr_t>
  SYMBOL_HOOK(std::initializer_list<PCWSTR> names, P *original, H hook = nullptr,
              bool isOptional = false)
      : symbols(names), pOriginalFunction((void *)original), hookFunction((void *)hook),
        optional(isOptional) {}
};

bool HookSymbols(HMODULE module, const SYMBOL_HOOK *symbolHooks, size_t symbolHooksCount);

using WH_WINDOW_SUBCLASS_PROC_T = LRESULT(CALLBACK *)(HWND, UINT, WPARAM, LPARAM, DWORD_PTR);
BOOL SetWindowSubclassFromAnyThread(HWND hWnd, WH_WINDOW_SUBCLASS_PROC_T proc, DWORD_PTR data);
BOOL RemoveWindowSubclassFromAnyThread(HWND hWnd, WH_WINDOW_SUBCLASS_PROC_T proc);

} // namespace WindhawkUtils

// Called by the EP glue so the shim knows which module hosts it.
void SoundPanelShim_SetModule(HMODULE module);
