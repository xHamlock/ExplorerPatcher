// The Control Center ("Settings") button of the Windows 10 style taskbar is a native explorer.exe
// window (class "ControlCenterButton") whose gear is not drawn through any API that can be
// substituted reliably. Instead, a small click-through layered window is kept exactly on top of
// the button and paints a Windows 10 style volume icon (it follows the master volume and mute
// state); the native button below still receives every click. x64 only, explorer.exe only.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <endpointvolume.h>
#include <mmdeviceapi.h>

#include <algorithm>

#include "SoundPanel.h"
#include "windhawk_utils.h"

#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "user32.lib")

namespace {

// Segoe MDL2 Assets: the font of the Windows 10 tray icons.
constexpr WCHAR kMute = 0xE74F;
constexpr WCHAR kVolume0 = 0xE992;
constexpr WCHAR kVolume1 = 0xE993;
constexpr WCHAR kVolume2 = 0xE994;
constexpr WCHAR kVolume3 = 0xE995;
const WCHAR kClass[] = L"ExplorerPatcherSoundPanelCcOverlay";
constexpr UINT_PTR kTimer = 1;

HWND g_overlay = nullptr;
HWND g_tray = nullptr;
HWND g_button = nullptr;
RECT g_rect{};
COLORREF g_bg = RGB(32, 32, 32);
bool g_hover = false, g_pressed = false;
WCHAR g_glyph = kVolume3;
HFONT g_font = nullptr;
int g_fontSize = 0;
LONG g_logged = 0;
ULONGLONG g_volumeChecked = 0, g_colorSampled = 0;

WCHAR CurrentVolumeGlyph() {
  WCHAR glyph = kVolume3;
  IMMDeviceEnumerator *enumerator = nullptr;
  IMMDevice *device = nullptr;
  IAudioEndpointVolume *volume = nullptr;
  if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER,
                                 __uuidof(IMMDeviceEnumerator),
                                 reinterpret_cast<void **>(&enumerator))) &&
      SUCCEEDED(enumerator->GetDefaultAudioEndpoint(eRender, eMultimedia, &device)) &&
      SUCCEEDED(device->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_INPROC_SERVER, nullptr,
                                 reinterpret_cast<void **>(&volume)))) {
    BOOL muted = FALSE;
    float level = 1.0f;
    volume->GetMute(&muted);
    volume->GetMasterVolumeLevelScalar(&level);
    if (muted)
      glyph = kMute;
    else if (level <= 0.005f)
      glyph = kVolume0;
    else if (level < 0.34f)
      glyph = kVolume1;
    else if (level < 0.67f)
      glyph = kVolume2;
    else
      glyph = kVolume3;
  }
  if (volume)
    volume->Release();
  if (device)
    device->Release();
  if (enumerator)
    enumerator->Release();
  return glyph;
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
  int size = MulDiv(16, static_cast<int>(GetDpiForWindow(window)), 96);
  if (!g_font || g_fontSize != size) {
    if (g_font)
      DeleteObject(g_font);
    LOGFONTW lf{};
    lf.lfHeight = -size;
    lf.lfWeight = FW_NORMAL;
    lf.lfQuality = ANTIALIASED_QUALITY;
    lf.lfCharSet = DEFAULT_CHARSET;
    wcscpy_s(lf.lfFaceName, L"Segoe MDL2 Assets");
    g_font = CreateFontIndirectW(&lf);
    g_fontSize = size;
  }
  HGDIOBJ old = g_font ? SelectObject(dc, g_font) : nullptr;
  SetBkMode(dc, TRANSPARENT);
  SetTextColor(dc, text);
  WCHAR glyph[2] = {g_glyph, 0};
  DrawTextW(dc, glyph, 1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_NOCLIP);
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
  if (!g_volumeChecked || now - g_volumeChecked > 400) {
    g_volumeChecked = now;
    WCHAR glyph = CurrentVolumeGlyph();
    if (glyph != g_glyph) {
      g_glyph = glyph;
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
  CoInitializeEx(nullptr, COINIT_MULTITHREADED);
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
