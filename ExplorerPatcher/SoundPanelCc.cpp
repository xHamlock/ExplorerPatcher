// The Control Center ("Settings") button of the Windows 10 style taskbar is drawn by explorer.exe
// itself as a single Segoe MDL2 gear glyph (U+E713). Draw network + volume glyphs there instead,
// like the Windows 11 Quick Settings button. x64 only, explorer.exe only.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <iphlpapi.h>

#include <string>
#include <vector>

#include "SoundPanel.h"
#include "windhawk_utils.h"

#pragma comment(lib, "iphlpapi.lib")

namespace {

constexpr WCHAR kGear = 0xE713;
constexpr WCHAR kWifi = 0xE701;
constexpr WCHAR kEthernet = 0xE839;
constexpr WCHAR kVolume = 0xE767;
constexpr double kFontScale = 0.74;

using ExtTextOutW_t = BOOL(WINAPI *)(HDC, int, int, UINT, const RECT *, LPCWSTR, UINT, const INT *);
using TextOutW_t = BOOL(WINAPI *)(HDC, int, int, LPCWSTR, int);
using DrawTextW_t = int(WINAPI *)(HDC, LPCWSTR, int, LPRECT, UINT);
using DrawTextExW_t = int(WINAPI *)(HDC, LPWSTR, int, LPRECT, UINT, LPDRAWTEXTPARAMS);

ExtTextOutW_t g_ExtTextOutW = nullptr;
TextOutW_t g_TextOutW = nullptr;
DrawTextW_t g_DrawTextW = nullptr;
DrawTextExW_t g_DrawTextExW = nullptr;

LONG g_logged = 0;

bool Enabled() { return Wh_GetIntSetting(L"taskbar.ccButtonIcon") != 0; }

bool IsWifiOnly() {
  static ULONGLONG checked = 0;
  static bool wifi = false;
  ULONGLONG now = GetTickCount64();
  if (checked && now - checked < 5000)
    return wifi;
  checked = now;
  wifi = false;
  ULONG size = 16 * 1024;
  std::vector<BYTE> buffer(size);
  auto *adapters = reinterpret_cast<IP_ADAPTER_ADDRESSES *>(buffer.data());
  const ULONG flags = GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER;
  ULONG result = GetAdaptersAddresses(AF_UNSPEC, flags, nullptr, adapters, &size);
  if (result == ERROR_BUFFER_OVERFLOW) {
    buffer.resize(size);
    adapters = reinterpret_cast<IP_ADAPTER_ADDRESSES *>(buffer.data());
    result = GetAdaptersAddresses(AF_UNSPEC, flags, nullptr, adapters, &size);
  }
  if (result != NO_ERROR)
    return wifi;
  bool hasWifi = false, hasEthernet = false;
  for (auto *a = adapters; a; a = a->Next) {
    if (a->OperStatus != IfOperStatusUp)
      continue;
    if (a->IfType == IF_TYPE_IEEE80211)
      hasWifi = true;
    else if (a->IfType == IF_TYPE_ETHERNET_CSMACD)
      hasEthernet = true;
  }
  wifi = hasWifi && !hasEthernet;
  return wifi;
}

std::wstring Glyphs() {
  std::wstring text;
  text.push_back(IsWifiOnly() ? kWifi : kEthernet);
  text.push_back(kVolume);
  return text;
}

DWORD TaskbarThread() {
  static DWORD thread = 0;
  if (!thread) {
    if (HWND tray = FindWindowW(L"Shell_TrayWnd", nullptr))
      thread = GetWindowThreadProcessId(tray, nullptr);
  }
  return thread;
}

bool IsGear(LPCWSTR text, int count) {
  if (!text || text[0] != kGear)
    return false;
  return count == 1 || (count == -1 && text[1] == 0);
}

// Is this DC the Control Center button? Memory (buffered paint) DCs have no window: accept
// them only on the taskbar thread.
bool IsButtonDc(HDC dc, const char *api) {
  bool match = false;
  WCHAR cls[64] = L"";
  HWND window = WindowFromDC(dc);
  if (window) {
    GetClassNameW(window, cls, _countof(cls));
    match = !wcscmp(cls, L"ControlCenterButton");
  } else {
    match = GetCurrentThreadId() == TaskbarThread();
  }
  if (InterlockedIncrement(&g_logged) <= 6)
    Wh_Log(L"Gear glyph drawn via %hs: window class '%s', %s", api, window ? cls : L"(memory DC)",
           match ? L"replaced" : L"left alone");
  return match && Enabled();
}

struct SmallFont {
  HDC dc;
  HFONT old = nullptr, mine = nullptr;
  explicit SmallFont(HDC hdc) : dc(hdc) {
    HFONT current = static_cast<HFONT>(GetCurrentObject(hdc, OBJ_FONT));
    LOGFONTW lf{};
    if (current && GetObjectW(current, sizeof(lf), &lf)) {
      lf.lfHeight = static_cast<LONG>(lf.lfHeight * kFontScale);
      lf.lfWidth = 0;
      mine = CreateFontIndirectW(&lf);
      if (mine)
        old = static_cast<HFONT>(SelectObject(hdc, mine));
    }
  }
  ~SmallFont() {
    if (mine) {
      SelectObject(dc, old);
      DeleteObject(mine);
    }
  }
};

BOOL WINAPI Hook_ExtTextOutW(HDC dc, int x, int y, UINT options, const RECT *rect, LPCWSTR text,
                             UINT count, const INT *dx) {
  if (count == 1 && IsGear(text, 1) && IsButtonDc(dc, "ExtTextOutW")) {
    std::wstring glyphs = Glyphs();
    SIZE original{}, replaced{};
    GetTextExtentPoint32W(dc, text, 1, &original);
    SmallFont font(dc);
    GetTextExtentPoint32W(dc, glyphs.c_str(), (int)glyphs.size(), &replaced);
    return g_ExtTextOutW(dc, x + (original.cx - replaced.cx) / 2, y + (original.cy - replaced.cy) / 2,
                         options, rect, glyphs.c_str(), (UINT)glyphs.size(), nullptr);
  }
  return g_ExtTextOutW(dc, x, y, options, rect, text, count, dx);
}

BOOL WINAPI Hook_TextOutW(HDC dc, int x, int y, LPCWSTR text, int count) {
  if (count == 1 && IsGear(text, 1) && IsButtonDc(dc, "TextOutW")) {
    std::wstring glyphs = Glyphs();
    SIZE original{}, replaced{};
    GetTextExtentPoint32W(dc, text, 1, &original);
    SmallFont font(dc);
    GetTextExtentPoint32W(dc, glyphs.c_str(), (int)glyphs.size(), &replaced);
    return g_TextOutW(dc, x + (original.cx - replaced.cx) / 2, y + (original.cy - replaced.cy) / 2,
                      glyphs.c_str(), (int)glyphs.size());
  }
  return g_TextOutW(dc, x, y, text, count);
}

int WINAPI Hook_DrawTextW(HDC dc, LPCWSTR text, int count, LPRECT rect, UINT format) {
  if (rect && !(format & DT_CALCRECT) && IsGear(text, count) && IsButtonDc(dc, "DrawTextW")) {
    std::wstring glyphs = Glyphs();
    SmallFont font(dc);
    return g_DrawTextW(dc, glyphs.c_str(), (int)glyphs.size(), rect, format);
  }
  return g_DrawTextW(dc, text, count, rect, format);
}

int WINAPI Hook_DrawTextExW(HDC dc, LPWSTR text, int count, LPRECT rect, UINT format,
                            LPDRAWTEXTPARAMS params) {
  if (rect && !(format & DT_CALCRECT) && IsGear(text, count) && IsButtonDc(dc, "DrawTextExW")) {
    std::wstring glyphs = Glyphs();
    SmallFont font(dc);
    return g_DrawTextExW(dc, glyphs.data(), (int)glyphs.size(), rect, format, params);
  }
  return g_DrawTextExW(dc, text, count, rect, format, params);
}

} // namespace

extern "C" void EP_SoundPanel_StartCcButton(void) {
  HMODULE user32 = GetModuleHandleW(L"user32.dll");
  HMODULE gdi32 = GetModuleHandleW(L"gdi32.dll");
  if (!user32 || !gdi32)
    return;
  bool ok = true;
  ok &= Wh_SetFunctionHook(reinterpret_cast<void *>(GetProcAddress(gdi32, "ExtTextOutW")),
                           reinterpret_cast<void *>(Hook_ExtTextOutW),
                           reinterpret_cast<void **>(&g_ExtTextOutW)) != FALSE;
  ok &= Wh_SetFunctionHook(reinterpret_cast<void *>(GetProcAddress(gdi32, "TextOutW")),
                           reinterpret_cast<void *>(Hook_TextOutW),
                           reinterpret_cast<void **>(&g_TextOutW)) != FALSE;
  ok &= Wh_SetFunctionHook(reinterpret_cast<void *>(GetProcAddress(user32, "DrawTextW")),
                           reinterpret_cast<void *>(Hook_DrawTextW),
                           reinterpret_cast<void **>(&g_DrawTextW)) != FALSE;
  ok &= Wh_SetFunctionHook(reinterpret_cast<void *>(GetProcAddress(user32, "DrawTextExW")),
                           reinterpret_cast<void *>(Hook_DrawTextExW),
                           reinterpret_cast<void **>(&g_DrawTextExW)) != FALSE;
  BOOL applied = Wh_ApplyHookOperations();
  Wh_Log(L"Control Center button glyph hooks: queued %d, applied %d", ok, applied);
}
