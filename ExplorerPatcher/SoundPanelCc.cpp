// The Control Center ("Settings") button of the Windows 10 style taskbar is a native explorer.exe
// window (class "ControlCenterButton") whose gear is not drawn through any API that can be
// substituted reliably. Instead, a small click-through layered window is kept exactly on top of
// the button and paints the Windows 11 style network + volume glyphs; the native button below
// still receives every click. x64 only, explorer.exe only.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <iphlpapi.h>

#include <algorithm>
#include <vector>

#include "SoundPanel.h"
#include "windhawk_utils.h"

#pragma comment(lib, "iphlpapi.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "user32.lib")

namespace {

constexpr WCHAR kWifi = 0xE701;
constexpr WCHAR kEthernet = 0xE839;
constexpr WCHAR kVolume = 0xE767;
const WCHAR kClass[] = L"ExplorerPatcherSoundPanelCcOverlay";
constexpr UINT_PTR kTimer = 1;

HWND g_overlay = nullptr;
HWND g_tray = nullptr;
HWND g_button = nullptr;
RECT g_rect{};
COLORREF g_bg = RGB(32, 32, 32);
bool g_hover = false, g_pressed = false;
WCHAR g_network = kEthernet;
HFONT g_font = nullptr;
int g_fontSize = 0;
LONG g_logged = 0;
ULONGLONG g_networkChecked = 0, g_colorSampled = 0;

bool IsWifiOnly() {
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
    return false;
  bool wifi = false, ethernet = false;
  for (auto *a = adapters; a; a = a->Next) {
    if (a->OperStatus != IfOperStatusUp)
      continue;
    if (a->IfType == IF_TYPE_IEEE80211)
      wifi = true;
    else if (a->IfType == IF_TYPE_ETHERNET_CSMACD)
      ethernet = true;
  }
  return wifi && !ethernet;
}

BOOL CALLBACK FindButtonProc(HWND window, LPARAM param) {
  WCHAR cls[64];
  if (GetClassNameW(window, cls, _countof(cls)) && !wcscmp(cls, L"ControlCenterButton")) {
    *reinterpret_cast<HWND *>(param) = window;
    return FALSE;
  }
  return TRUE;
}

HWND FindButton() {
  if (g_button && IsWindow(g_button))
    return g_button;
  g_button = nullptr;
  g_tray = FindWindowW(L"Shell_TrayWnd", nullptr);
  if (g_tray)
    EnumChildWindows(g_tray, FindButtonProc, reinterpret_cast<LPARAM>(&g_button));
  if (g_button && InterlockedIncrement(&g_logged) <= 3)
    Wh_Log(L"Control Center button found: %p", g_button);
  return g_button;
}

// The taskbar (or the overlay itself) must be what is visible at this point: when a full screen
// window or a menu covers the button, the overlay hides.
bool TaskbarAt(POINT pt) {
  HWND top = WindowFromPoint(pt);
  if (!top)
    return false;
  HWND root = GetAncestor(top, GA_ROOT);
  return root == g_tray || root == g_overlay;
}

COLORREF Blend(COLORREF base, COLORREF over, int percent) {
  auto mix = [&](int a, int b) { return (a * (100 - percent) + b * percent) / 100; };
  return RGB(mix(GetRValue(base), GetRValue(over)), mix(GetGValue(base), GetGValue(over)),
             mix(GetBValue(base), GetBValue(over)));
}

bool IsDark(COLORREF color) {
  int luma = (GetRValue(color) * 299 + GetGValue(color) * 587 + GetBValue(color) * 114) / 1000;
  return luma < 140;
}

void Paint(HWND window) {
  PAINTSTRUCT ps;
  HDC dc = BeginPaint(window, &ps);
  RECT rc;
  GetClientRect(window, &rc);
  COLORREF text = IsDark(g_bg) ? RGB(255, 255, 255) : RGB(0, 0, 0);
  COLORREF fill = g_bg;
  if (g_pressed)
    fill = Blend(g_bg, text, 8);
  else if (g_hover)
    fill = Blend(g_bg, text, 14);
  if (HBRUSH brush = CreateSolidBrush(fill)) {
    FillRect(dc, &rc, brush);
    DeleteObject(brush);
  }
  int width = rc.right - rc.left;
  int half = width / 2;
  // Each glyph gets its own half of the button, so they can never overlap.
  int size = std::clamp(half - 2, 9, 16);
  if (!g_font || g_fontSize != size) {
    if (g_font)
      DeleteObject(g_font);
    LOGFONTW lf{};
    lf.lfHeight = -size;
    lf.lfWeight = FW_NORMAL;
    lf.lfQuality = ANTIALIASED_QUALITY;
    lf.lfCharSet = DEFAULT_CHARSET;
    wcscpy_s(lf.lfFaceName, L"Segoe Fluent Icons");
    g_font = CreateFontIndirectW(&lf);
    g_fontSize = size;
  }
  HGDIOBJ old = g_font ? SelectObject(dc, g_font) : nullptr;
  SetBkMode(dc, TRANSPARENT);
  SetTextColor(dc, text);
  const UINT flags = DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_NOCLIP;
  RECT leftHalf{rc.left, rc.top, rc.left + half, rc.bottom};
  RECT rightHalf{rc.left + half, rc.top, rc.right, rc.bottom};
  WCHAR network[2] = {g_network, 0};
  WCHAR volume[2] = {kVolume, 0};
  DrawTextW(dc, network, 1, &leftHalf, flags);
  DrawTextW(dc, volume, 1, &rightHalf, flags);
  if (old)
    SelectObject(dc, old);
  EndPaint(window, &ps);
}

void Tick() {
  bool enabled = Wh_GetIntSetting(L"taskbar.ccButtonIcon") != 0;
  HWND button = enabled ? FindButton() : nullptr;
  RECT rect{};
  bool show = button && IsWindowVisible(button) && GetWindowRect(button, &rect) &&
              rect.right - rect.left > 8 && rect.bottom - rect.top > 8;
  if (show) {
    POINT center{(rect.left + rect.right) / 2, (rect.top + rect.bottom) / 2};
    show = TaskbarAt(center);
  }
  if (!show) {
    if (IsWindowVisible(g_overlay))
      ShowWindow(g_overlay, SW_HIDE);
    g_hover = g_pressed = false;
    return;
  }

  POINT cursor{};
  GetCursorPos(&cursor);
  bool hover = PtInRect(&rect, cursor) && TaskbarAt(cursor);
  bool pressed = hover && (GetAsyncKeyState(VK_LBUTTON) & 0x8000);
  bool changed = hover != g_hover || pressed != g_pressed || !EqualRect(&rect, &g_rect);
  g_hover = hover;
  g_pressed = pressed;

  ULONGLONG now = GetTickCount64();
  // Taskbar colour: a pixel of the bar just left of the button, outside the overlay (once a second).
  if (!hover && (!g_colorSampled || now - g_colorSampled > 1000)) {
    g_colorSampled = now;
    if (HDC screen = GetDC(nullptr)) {
      COLORREF sample = GetPixel(screen, rect.left - 2, rect.top + 1);
      ReleaseDC(nullptr, screen);
      if (sample != CLR_INVALID && sample != g_bg) {
        g_bg = sample;
        changed = true;
      }
    }
  }
  if (!g_networkChecked || now - g_networkChecked > 5000) {
    g_networkChecked = now;
    WCHAR network = IsWifiOnly() ? kWifi : kEthernet;
    if (network != g_network) {
      g_network = network;
      changed = true;
    }
  }

  bool wasVisible = IsWindowVisible(g_overlay) != FALSE;
  g_rect = rect;
  SetWindowPos(g_overlay, HWND_TOPMOST, rect.left, rect.top, rect.right - rect.left,
               rect.bottom - rect.top, SWP_NOACTIVATE | SWP_SHOWWINDOW);
  if (changed || !wasVisible)
    InvalidateRect(g_overlay, nullptr, FALSE);
}

LRESULT CALLBACK OverlayProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
  switch (message) {
  case WM_PAINT:
    Paint(window);
    return 0;
  case WM_ERASEBKGND:
    return 1;
  case WM_NCHITTEST:
    return HTTRANSPARENT;
  case WM_MOUSEACTIVATE:
    return MA_NOACTIVATE;
  case WM_TIMER:
    if (wParam == kTimer)
      Tick();
    return 0;
  }
  return DefWindowProcW(window, message, wParam, lParam);
}

DWORD WINAPI OverlayThread(LPVOID) {
  HINSTANCE instance = GetModuleHandleW(nullptr);
  WNDCLASSEXW wc{sizeof(wc)};
  wc.lpfnWndProc = OverlayProc;
  wc.hInstance = instance;
  wc.lpszClassName = kClass;
  wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  RegisterClassExW(&wc);
  g_overlay = CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE |
                                  WS_EX_TOOLWINDOW | WS_EX_TOPMOST,
                              kClass, L"", WS_POPUP, 0, 0, 10, 10, nullptr, nullptr, instance,
                              nullptr);
  if (!g_overlay) {
    Wh_Log(L"Control Center overlay: CreateWindowEx failed (%u)", GetLastError());
    return 0;
  }
  SetLayeredWindowAttributes(g_overlay, 0, 255, LWA_ALPHA);
  SetTimer(g_overlay, kTimer, 100, nullptr);
  Wh_Log(L"Control Center button overlay started");
  MSG msg;
  while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
    TranslateMessage(&msg);
    DispatchMessageW(&msg);
  }
  return 0;
}

} // namespace

extern "C" void EP_SoundPanel_StartCcButton(void) {
  HANDLE thread = CreateThread(nullptr, 0, OverlayThread, nullptr, 0, nullptr);
  if (thread)
    CloseHandle(thread);
}
