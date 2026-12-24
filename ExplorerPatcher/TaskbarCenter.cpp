#include "TaskbarCenter.h"
#include <shlobj.h>
#include <cstdarg>

#include "../ep_weather_host/ep_weather_host_h.h"
#include <intrin.h>

extern "C"
{

DEFINE_GUID(POLID_TurnOffSPIAnimations, 0xD7AF00A, 0xB468, 0x4A39, 0xB0, 0x16, 0x33, 0x3E, 0x22, 0x77, 0xAB, 0xED);
extern int(*SHWindowsPolicy)(REFIID);
extern HWND PeopleButton_LastHWND;
extern DWORD dwWeatherToLeft;
extern DWORD dwOldTaskbarAl;
extern DWORD dwMMOldTaskbarAl;
extern DWORD dwSearchboxTaskbarMode;
extern wchar_t* EP_TASKBAR_LENGTH_PROP_NAME;
extern IEPWeather* epw;
#define EP_TASKBAR_LENGTH_TOO_SMALL 20
BOOL bTaskbarCenterHasPatchedSHWindowsPolicy = FALSE;
UINT atomPeopleBand = 0;
UINT atomMSTaskListWClass = 0;
UINT atomMSTaskSwWClass = 0;

HRESULT TaskbarCenter_Center(HWND hWnd, HWND hWndTaskbar, RECT rc, BOOL bIsTaskbarHorizontal)
{
	HRESULT hr = S_OK;
	VARIANT vtChild[10];
	VARIANT vt;
	long k = 0, kk = 0;

	IAccessible* pAccessible = nullptr;
	AccessibleObjectFromWindow(hWnd, 0, IID_PPV_ARGS(&pAccessible));
	if (pAccessible)
	{
		pAccessible->get_accChildCount(&kk);
		if (kk <= 10)
		{
			AccessibleChildren(pAccessible, 0, kk, vtChild, &k);
			for (int i = 0; i < k; ++i)
			{
				if (vtChild[i].vt == VT_DISPATCH)
				{
					IDispatch* pDisp = vtChild[i].pdispVal;
					IAccessible* pChild = nullptr;
					pDisp->QueryInterface(IID_PPV_ARGS(&pChild));
					if (pChild)
					{
						vt.vt = VT_I4;
						vt.lVal = CHILDID_SELF;
						pChild->get_accRole(vt, &vt);
						if (vt.lVal == ROLE_SYSTEM_TOOLBAR)
						{
							IAccessible* pLast = nullptr;
							kk = 0;
							pChild->get_accChildCount(&kk);
							if (kk <= 1)
							{
								SetPropW(hWnd, EP_TASKBAR_LENGTH_PROP_NAME, (HANDLE)-1);
							}
							else if (kk >= 2)
							{
								vt.vt = VT_I4;
								vt.lVal = kk - 1;
								long x = 0, y = 0, w = 0, h = 0, d = 0;
								pChild->accLocation(&x, &y, &w, &h, vt);
								if (bIsTaskbarHorizontal ? (x == -1 || w < EP_TASKBAR_LENGTH_TOO_SMALL) : (y == -1 || h < EP_TASKBAR_LENGTH_TOO_SMALL))
								{
									hr = E_FAIL;
								}
								else
								{
									if (kk >= 3)
									{
										d = (bIsTaskbarHorizontal ? ((x - rc.left) + w) : ((y - rc.top) + h));
										vt.vt = VT_I4;
										vt.lVal = 1;
										x = 0, y = 0, w = 0, h = 0;
										pChild->accLocation(&x, &y, &w, &h, vt);
										if (bIsTaskbarHorizontal ? w == 0 : h == 0)
										{
											vt.vt = VT_I4;
											vt.lVal = 2;
											x = 0, y = 0, w = 0, h = 0;
											pChild->accLocation(&x, &y, &w, &h, vt);
										}
										if (bIsTaskbarHorizontal ? (x == -1 || w < EP_TASKBAR_LENGTH_TOO_SMALL) : (y == -1 || h < EP_TASKBAR_LENGTH_TOO_SMALL))
										{
											hr = E_FAIL;
										}
										else
										{
											if (!((GetKeyState(VK_LBUTTON) < 0) && (GetForegroundWindow() == hWndTaskbar)))
											{
												SetPropW(hWnd, EP_TASKBAR_LENGTH_PROP_NAME, (HANDLE)(UINT_PTR)(bIsTaskbarHorizontal ? (d - (x - rc.left)) : (d - (y - rc.top))));
											}
										}
									}
									else
									{
										if (!((GetKeyState(VK_LBUTTON) < 0) && (GetForegroundWindow() == hWndTaskbar)))
										{
											SetPropW(hWnd, EP_TASKBAR_LENGTH_PROP_NAME, (HANDLE)(UINT_PTR)(bIsTaskbarHorizontal ? w : h));
										}
									}
								}
							}
						}
						pChild->Release();
					}
					pDisp->Release();
				}
			}
		}
		pAccessible->Release();
	}
	return hr;
}

// Optional diagnostics: HKCU\Software\ExplorerPatcher\SoundPanel\DebugLog = 1 writes the layout of the
// Start/search block to %LOCALAPPDATA%\ExplorerPatcher\SoundPanel\taskbar_layout.txt.
static void TaskbarCenter_Trace(const wchar_t* fmt, ...)
{
	static ULONGLONG ullLastCheck = 0;
	static DWORD dwEnabled = 0;
	ULONGLONG ullNow = GetTickCount64();
	if (!ullLastCheck || ullNow - ullLastCheck > 3000)
	{
		ullLastCheck = ullNow;
		DWORD dwSize = sizeof(DWORD);
		dwEnabled = 0;
		RegGetValueW(HKEY_CURRENT_USER, L"Software\\ExplorerPatcher\\SoundPanel", L"DebugLog", RRF_RT_REG_DWORD, nullptr, &dwEnabled, &dwSize);
	}
	if (!dwEnabled) return;
	WCHAR wszText[400];
	va_list args;
	va_start(args, fmt);
	_vsnwprintf_s(wszText, ARRAYSIZE(wszText), _TRUNCATE, fmt, args);
	va_end(args);
	WCHAR wszLocal[MAX_PATH];
	if (FAILED(SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, SHGFP_TYPE_CURRENT, wszLocal))) return;
	WCHAR wszDir[MAX_PATH];
	swprintf_s(wszDir, L"%s\\ExplorerPatcher\\SoundPanel", wszLocal);
	SHCreateDirectoryExW(nullptr, wszDir, nullptr);
	WCHAR wszFile[MAX_PATH];
	swprintf_s(wszFile, L"%s\\taskbar_layout.txt", wszDir);
	HANDLE hFile = CreateFileW(wszFile, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (hFile == INVALID_HANDLE_VALUE) return;
	if (GetFileSize(hFile, nullptr) < 1048576)
	{
		SYSTEMTIME st;
		GetLocalTime(&st);
		WCHAR wszLine[480];
		int n = swprintf_s(wszLine, L"%02u:%02u:%02u.%03u %s\r\n", st.wHour, st.wMinute, st.wSecond, st.wMilliseconds, wszText);
		char szUtf8[1024];
		int cb = n > 0 ? WideCharToMultiByte(CP_UTF8, 0, wszLine, n, szUtf8, sizeof(szUtf8), nullptr, nullptr) : 0;
		DWORD dwWritten = 0;
		if (cb > 0) WriteFile(hFile, szUtf8, (DWORD)cb, &dwWritten, nullptr);
	}
	CloseHandle(hFile);
}

// The apps can end up under the search button when the buttons on the left change (visibility or
// width) without the task list being asked to lay itself out again; opening an app fixes it, because
// that triggers a layout. This watcher notices the mismatch and asks the taskbar for a layout, the
// same way FixUpCenteredTaskbar does.
static volatile LONG g_lBlockSignature = 0;
static volatile HWND g_hWndWatchedTaskbar = nullptr;

static LONG TaskbarCenter_BlockSignature(HWND hWndTaskbar)
{
	ULONG ulHash = 2166136261u;
	HWND hChild = nullptr;
	while ((hChild = FindWindowExW(hWndTaskbar, hChild, nullptr, nullptr)))
	{
		WCHAR wszClass[64] = L"";
		if (!GetClassNameW(hChild, wszClass, ARRAYSIZE(wszClass))) continue;
		if (wcscmp(wszClass, L"TrayButton") && wcscmp(wszClass, L"Start") && wcscmp(wszClass, L"TrayDummySearchControl")) continue;
		if (!IsWindowVisible(hChild)) continue;
		RECT rcChild;
		GetWindowRect(hChild, &rcChild);
		ulHash = (ulHash ^ (ULONG)(rcChild.right - rcChild.left)) * 16777619u;
		ulHash = (ulHash ^ (ULONG)(rcChild.bottom - rcChild.top)) * 16777619u;
	}
	return (LONG)ulHash;
}

static DWORD WINAPI TaskbarCenter_Watcher(LPVOID)
{
	LONG lPending = 0;
	int nStable = 0;
	int nAttempts = 0;
	for (;;)
	{
		Sleep(500);
		HWND hTaskbar = g_hWndWatchedTaskbar;
		if (!hTaskbar || !IsWindow(hTaskbar)) continue;
		LONG lNow = TaskbarCenter_BlockSignature(hTaskbar);
		LONG lUsed = g_lBlockSignature;
		if (lNow == lUsed)
		{
			nStable = 0;
			nAttempts = 0;
			lPending = 0;
			continue;
		}
		if (lNow != lPending)
		{
			// Still changing: wait until it holds still for two checks.
			lPending = lNow;
			nStable = 1;
			nAttempts = 0;
			continue;
		}
		if (++nStable >= 2 && nAttempts < 3)
		{
			++nAttempts;
			nStable = 0;
			TaskbarCenter_Trace(L"layout out of date (used %08X, now %08X): refreshing, attempt %d", (unsigned)lUsed, (unsigned)lNow, nAttempts);
			PostMessageW(hTaskbar, WM_DWMCOMPOSITIONCHANGED, 0, 0); // same trigger as FixUpCenteredTaskbar
		}
	}
	return 0;
}

static void TaskbarCenter_RememberLayout(HWND hWndTaskbar)
{
	WCHAR wszClass[64] = L"";
	GetClassNameW(hWndTaskbar, wszClass, ARRAYSIZE(wszClass));
	if (wcscmp(wszClass, L"Shell_TrayWnd")) return; // primary taskbar only
	g_hWndWatchedTaskbar = hWndTaskbar;
	InterlockedExchange(&g_lBlockSignature, TaskbarCenter_BlockSignature(hWndTaskbar));
	static LONG s_lWatcherStarted = 0;
	if (!InterlockedExchange(&s_lWatcherStarted, 1))
	{
		HANDLE hThread = CreateThread(nullptr, 0, TaskbarCenter_Watcher, nullptr, 0, nullptr);
		if (hThread) CloseHandle(hThread);
	}
}

// Gap (pixels at 96 DPI, may be negative) between the Start/search block and the first app.
// Chosen in the EP settings window: HKCU\Software\ExplorerPatcher\SoundPanel\TaskbarGap (index).
static long TaskbarCenter_GapAt96Dpi()
{
	static const long kTable[] = { -6, -4, -2, 0, 2, 4, 8 };
	static ULONGLONG ullLastRead = 0;
	static long lCached = -2;
	ULONGLONG ullNow = GetTickCount64();
	if (!ullLastRead || ullNow - ullLastRead > 2000)
	{
		ullLastRead = ullNow;
		DWORD dwIndex = 2, dwSize = sizeof(dwIndex);
		RegGetValueW(HKEY_CURRENT_USER, L"Software\\ExplorerPatcher\\SoundPanel", L"TaskbarGap", RRF_RT_REG_DWORD, nullptr, &dwIndex, &dwSize);
		lCached = dwIndex < ARRAYSIZE(kTable) ? kTable[dwIndex] : -2;
	}
	return lCached;
}

BOOL TaskbarCenter_GetClientRectHook(HWND hWnd, LPRECT lpRect)
{
	BOOL bWasCalled = FALSE;
	if (!atomMSTaskListWClass) atomMSTaskListWClass = RegisterWindowMessageW(L"MSTaskListWClass");
	if (GetClassWord(hWnd, GCW_ATOM) == atomMSTaskListWClass)
	{
		if (!atomMSTaskSwWClass) atomMSTaskSwWClass = RegisterWindowMessageW(L"MSTaskSwWClass");
		HWND hwndParent = GetParent(hWnd);
		BOOL bIsPrimaryTaskbar = (GetClassWord(hwndParent, GCW_ATOM) == atomMSTaskSwWClass);
		DWORD dwSetting = (bIsPrimaryTaskbar ? dwOldTaskbarAl : dwMMOldTaskbarAl);
		BOOL bCenteringEnabled = TaskbarCenter_ShouldCenter(dwSetting);
		if (!bCenteringEnabled && GetPropW(hWnd, EP_TASKBAR_LENGTH_PROP_NAME))
		{
			RemovePropW(hWnd, EP_TASKBAR_LENGTH_PROP_NAME);
		}
		if (!bCenteringEnabled && !epw)
		{
			return GetClientRect(hWnd, lpRect); // Early out
		}
		HWND hWndStart = nullptr;
		RECT rcStart = { 0, 0, 0, 0 };
		HWND hWndTaskbar = nullptr;
		if (bIsPrimaryTaskbar)
		{
			hWndTaskbar = GetParent(GetParent(hwndParent));
		}
		else
		{
			hWndTaskbar = GetParent(hwndParent);
		}
		hWndStart = FindWindowExW(hWndTaskbar, nullptr, L"Start", nullptr);
		BOOL bIsTaskbarHorizontal = TaskbarCenter_IsTaskbarHorizontal(hWnd);
		HWND hReBarWindow32 = nullptr;
		if (bIsPrimaryTaskbar) hReBarWindow32 = FindWindowExW(hWndTaskbar, nullptr, L"ReBarWindow32", nullptr);
		HWND hPeopleBand = nullptr;
		if (bIsPrimaryTaskbar) hPeopleBand = FindWindowExW(hReBarWindow32, nullptr, L"PeopleBand", nullptr);
		BOOL bIsWeatherAvailable = hPeopleBand && dwWeatherToLeft;
		BOOL bWasLeftAlignedDueToSpaceConstraints = FALSE;
		if (bCenteringEnabled)
		{
			if (hWndStart)
			{
				GetClientRect(hWndStart, &rcStart);
				HWND hTrayButton = nullptr;
				const wchar_t* pCn = L"TrayButton";
				if (/*!IsWindows11() &&*/ dwSearchboxTaskbarMode == 2) pCn = L"TrayDummySearchControl";
				while ((hTrayButton = FindWindowExW(hWndTaskbar, hTrayButton, pCn, nullptr)))
				{
					if (pCn == L"TrayButton" && !IsWindowVisible(hTrayButton)) continue;
					RECT rcTrayButton;
					GetClientRect(hTrayButton, &rcTrayButton);
					if (bIsTaskbarHorizontal)
					{
						rcStart.right += (rcTrayButton.right - rcTrayButton.left);
					}
					else
					{
						rcStart.bottom += (rcTrayButton.bottom - rcTrayButton.top);
					}
					if (pCn == L"TrayDummySearchControl") {
						pCn = L"TrayButton";
						hTrayButton = nullptr;
					}
				}
				if (TaskbarCenter_ShouldStartBeCentered(dwSetting))
				{
					// Leave a little room between the Start/search/task view block and the first app.
					UINT dpiGap = GetDpiForWindow(hWnd);
					long dwGap = MulDiv(TaskbarCenter_GapAt96Dpi(), dpiGap ? dpiGap : 96, 96);
					if (bIsTaskbarHorizontal) rcStart.right += dwGap;
					else rcStart.bottom += dwGap;
				}
				TaskbarCenter_RememberLayout(hWndTaskbar);
				{
					static LONG lLastBlock = -1;
					LONG lBlock = bIsTaskbarHorizontal ? rcStart.right : rcStart.bottom;
					if (lBlock != lLastBlock)
					{
						TaskbarCenter_Trace(L"left block %ld -> %ld", lLastBlock, lBlock);
						HWND hChild = nullptr;
						while ((hChild = FindWindowExW(hWndTaskbar, hChild, nullptr, nullptr)))
						{
							WCHAR wszClass[64] = L"";
							GetClassNameW(hChild, wszClass, ARRAYSIZE(wszClass));
							if (!wcscmp(wszClass, L"TrayButton") || !wcscmp(wszClass, L"TrayDummySearchControl") || !wcscmp(wszClass, L"Start") || !wcscmp(wszClass, L"ControlCenterButton"))
							{
								RECT rcChild;
								GetWindowRect(hChild, &rcChild);
								TaskbarCenter_Trace(L"  %s hwnd=%p visible=%d width=%ld", wszClass, hChild, IsWindowVisible(hChild) ? 1 : 0, rcChild.right - rcChild.left);
							}
						}
						lLastBlock = lBlock;
					}
				}
			}
			RECT rc;
			GetWindowRect(hWnd, &rc);
			MONITORINFO mi;
			ZeroMemory(&mi, sizeof(MONITORINFO));
			mi.cbSize = sizeof(MONITORINFO);
			GetMonitorInfoW(MonitorFromWindow(hWnd, MONITOR_DEFAULTTOPRIMARY), &mi);
			long dwLength = 0;
			TaskbarCenter_Center(hWnd, hWndTaskbar, mi.rcMonitor, bIsTaskbarHorizontal);
			if ((dwLength = (long)(UINT_PTR)GetPropW(hWnd, EP_TASKBAR_LENGTH_PROP_NAME)))
			{
				if (dwLength == -1)
				{
					if (TaskbarCenter_ShouldStartBeCentered(dwSetting) && hWndStart)
					{
						if (bIsTaskbarHorizontal)
						{
							SetWindowPos(hWndStart, nullptr, ((mi.rcMonitor.right - mi.rcMonitor.left) - (rcStart.right - rcStart.left)) / 2, rcStart.top, 0, 0, SWP_NOSIZE | SWP_FRAMECHANGED | SWP_ASYNCWINDOWPOS);
							RECT rcTrayButton;
							GetClientRect(hWndStart, &rcTrayButton);
							DWORD dwDim = (rcTrayButton.right - rcTrayButton.left);
							HWND hTrayButton = nullptr;
							const wchar_t* pCn = L"TrayButton";
							if (/*!IsWindows11() &&*/ dwSearchboxTaskbarMode == 2) pCn = L"TrayDummySearchControl";
							while ((hTrayButton = FindWindowExW(hWndTaskbar, hTrayButton, pCn, nullptr)))
							{
								if (pCn == L"TrayButton" && !IsWindowVisible(hTrayButton)) continue;
								GetClientRect(hTrayButton, &rcTrayButton);
								MoveWindow(hTrayButton, ((mi.rcMonitor.right - mi.rcMonitor.left) - (rcStart.right - rcStart.left)) / 2 + dwDim, rcStart.top, rcTrayButton.right, rcTrayButton.bottom, TRUE);
								if (!bIsPrimaryTaskbar) InvalidateRect(hTrayButton, nullptr, TRUE);
								dwDim += (rcTrayButton.right - rcTrayButton.left);
								if (pCn == L"TrayDummySearchControl") {
									pCn = L"TrayButton";
									hTrayButton = nullptr;
								}
							}
						}
						else
						{
							SetWindowPos(hWndStart, nullptr, rcStart.left, ((mi.rcMonitor.bottom - mi.rcMonitor.top) - (rcStart.bottom - rcStart.top)) / 2, 0, 0, SWP_NOSIZE | SWP_FRAMECHANGED | SWP_ASYNCWINDOWPOS);
							RECT rcTrayButton;
							GetClientRect(hWndStart, &rcTrayButton);
							DWORD dwDim = (rcTrayButton.bottom - rcTrayButton.top);
							HWND hTrayButton = nullptr;
							const wchar_t* pCn = L"TrayButton";
							if (/*!IsWindows11() &&*/ dwSearchboxTaskbarMode == 2) pCn = L"TrayDummySearchControl";
							while ((hTrayButton = FindWindowExW(hWndTaskbar, hTrayButton, pCn, nullptr)))
							{
								if (pCn == L"TrayButton" && !IsWindowVisible(hTrayButton)) continue;
								GetClientRect(hTrayButton, &rcTrayButton);
								MoveWindow(hTrayButton, rcStart.left, ((mi.rcMonitor.bottom - mi.rcMonitor.top) - (rcStart.bottom - rcStart.top)) / 2 + dwDim, rcTrayButton.right, rcTrayButton.bottom, TRUE);
								InvalidateRect(hTrayButton, nullptr, TRUE);
								dwDim += (rcTrayButton.bottom - rcTrayButton.top);
								if (pCn == L"TrayDummySearchControl") {
									pCn = L"TrayButton";
									hTrayButton = nullptr;
								}
							}
						}
						if (!bIsPrimaryTaskbar) InvalidateRect(hWndStart, nullptr, TRUE);
					}
				}
				else
				{
					RECT rcPeopleBand = { 0, 0, 0, 0 };
					RECT rcReBarWindow32 = { 0, 0, 0, 0 };
					if (hPeopleBand)
					{
						GetClientRect(hPeopleBand, &rcPeopleBand);
					}
					if (hReBarWindow32)
					{
						GetClientRect(hReBarWindow32, &rcReBarWindow32);
					}
					RECT rc;
					GetWindowRect(hWnd, &rc);
					//MARGINS mBand;
					//mBand.cxLeftWidth = 0; mBand.cxRightWidth = 0; mBand.cyBottomHeight = 0; mBand.cyTopHeight = 0;
					//if (bIsPrimaryTaskbar) SendMessageW(hReBarWindow32, RB_GETBANDMARGINS, 0, &mBand);
					//if (TaskbarCenter_ShouldStartBeCentered(dwSetting))
					//{
					//	rc.left -= mBand.cxLeftWidth;
					//}
					//else
					//{
					//	rc.left += mBand.cxLeftWidth;
					//}

					long dwAdd = 0;
					if (TaskbarCenter_ShouldStartBeCentered(dwSetting) && hWndStart)
					{
						dwAdd += (bIsTaskbarHorizontal ? (rcStart.right - rcStart.left) : (rcStart.bottom - rcStart.top));
					}
					bWasCalled = GetClientRect(hWnd, lpRect);
					long res = 0;
					if (bIsTaskbarHorizontal)
					{
						res = ((mi.rcMonitor.right - mi.rcMonitor.left) - dwLength - dwAdd) / 2 - (rc.left - mi.rcMonitor.left);
						if (res < 0)
						{
							dwLength -= abs(res) * 2;
							res = ((mi.rcMonitor.right - mi.rcMonitor.left) - dwLength - dwAdd) / 2 - (rc.left - mi.rcMonitor.left);
						}
						if (TaskbarCenter_ShouldStartBeCentered(dwSetting))
						{
							res += (rcStart.right - rcStart.left);
						}
					}
					else
					{
						res = ((mi.rcMonitor.bottom - mi.rcMonitor.top) - dwLength - dwAdd) / 2 - (rc.top - mi.rcMonitor.top);
						if (res < 0)
						{
							dwLength -= abs(res) * 2;
							res = ((mi.rcMonitor.bottom - mi.rcMonitor.top) - dwLength - dwAdd) / 2 - (rc.top - mi.rcMonitor.top);
						}
						if (TaskbarCenter_ShouldStartBeCentered(dwSetting))
						{
							res += (rcStart.bottom - rcStart.top);
						}
					}
					if ((res + dwLength + 50 >= (bIsTaskbarHorizontal ? lpRect->right : lpRect->bottom)))
					{
						if (TaskbarCenter_ShouldLeftAlignWhenSpaceConstrained(dwSetting) || !bIsTaskbarHorizontal)
						{
							bWasLeftAlignedDueToSpaceConstraints = TRUE;
							res = 0;
							if (bIsTaskbarHorizontal)
							{
								if (TaskbarCenter_ShouldStartBeCentered(dwSetting))
								{
									res += (rcStart.right - rcStart.left);
								}
							}
							else
							{
								if (TaskbarCenter_ShouldStartBeCentered(dwSetting))
								{
									res += (rcStart.bottom - rcStart.top);
								}
							}
						}
					}
					if (bIsTaskbarHorizontal)
					{
						lpRect->left = res;
						//lpRect->right = MIN(MAX(lpRect->right, MIN_DIM), MAX(res + dwLength + 100, MIN_DIM));
					}
					else
					{
						lpRect->top = res;
						//lpRect->bottom = MIN(MAX(lpRect->bottom, MIN_DIM), MAX(res + dwLength + 100, MIN_DIM));
					}
					if (TaskbarCenter_ShouldStartBeCentered(dwSetting) && hWndStart)
					{
						if (bIsTaskbarHorizontal)
						{
							SetWindowPos(hWndStart, nullptr, (rc.left - mi.rcMonitor.left) + lpRect->left - (rcStart.right - rcStart.left), rcStart.top, 0, 0, SWP_NOSIZE | SWP_FRAMECHANGED | SWP_ASYNCWINDOWPOS);
							RECT rcTrayButton;
							GetClientRect(hWndStart, &rcTrayButton);
							DWORD dwDim = (rcTrayButton.right - rcTrayButton.left);
							HWND hTrayButton = nullptr;
							const wchar_t* pCn = L"TrayButton";
							if (/*!IsWindows11() &&*/ dwSearchboxTaskbarMode == 2) pCn = L"TrayDummySearchControl";
							while ((hTrayButton = FindWindowExW(hWndTaskbar, hTrayButton, pCn, nullptr)))
							{
								if (pCn == L"TrayButton" && !IsWindowVisible(hTrayButton)) continue;
								GetClientRect(hTrayButton, &rcTrayButton);
								MoveWindow(hTrayButton, (rc.left - mi.rcMonitor.left) + lpRect->left - (rcStart.right - rcStart.left) + dwDim, rcStart.top, rcTrayButton.right, rcTrayButton.bottom, TRUE);
								if (!bIsPrimaryTaskbar) InvalidateRect(hTrayButton, nullptr, TRUE);
								dwDim += (rcTrayButton.right - rcTrayButton.left);
								if (pCn == L"TrayDummySearchControl") {
									pCn = L"TrayButton";
									hTrayButton = nullptr;
								}
							}
						}
						else
						{
							SetWindowPos(hWndStart, nullptr, rcStart.left, (rc.top - mi.rcMonitor.top) + lpRect->top - (rcStart.bottom - rcStart.top), 0, 0, SWP_NOSIZE | SWP_FRAMECHANGED | SWP_ASYNCWINDOWPOS);
							RECT rcTrayButton;
							GetClientRect(hWndStart, &rcTrayButton);
							DWORD dwDim = (rcTrayButton.bottom - rcTrayButton.top);
							HWND hTrayButton = nullptr;
							const wchar_t* pCn = L"TrayButton";
							if (/*!IsWindows11() &&*/ dwSearchboxTaskbarMode == 2) pCn = L"TrayDummySearchControl";
							while ((hTrayButton = FindWindowExW(hWndTaskbar, hTrayButton, pCn, nullptr)))
							{
								if (pCn == L"TrayButton" && !IsWindowVisible(hTrayButton)) continue;
								GetClientRect(hTrayButton, &rcTrayButton);
								MoveWindow(hTrayButton, rcStart.left, (rc.top - mi.rcMonitor.top) + lpRect->top - (rcStart.bottom - rcStart.top) + dwDim, rcTrayButton.right, rcTrayButton.bottom, TRUE);
								InvalidateRect(hTrayButton, nullptr, TRUE);
								dwDim += (rcTrayButton.bottom - rcTrayButton.top);
								if (pCn == L"TrayDummySearchControl") {
									pCn = L"TrayButton";
									hTrayButton = nullptr;
								}
							}
						}
						if (!bIsPrimaryTaskbar) InvalidateRect(hWndStart, nullptr, TRUE);
					}
				}
			}
		}
		if (bIsPrimaryTaskbar && epw)
		{
			BOOL bWeatherAlignment = FALSE;
			if (bIsWeatherAvailable)
			{
				bWeatherAlignment = TRUE;
			}
			else
			{
				bWeatherAlignment = FALSE;
			}
			/*if (bIsWeatherAvailable && bWasLeftAlignedDueToSpaceConstraints && dwWeatherToLeft == 2)
			{
				bWeatherAlignment = FALSE;
			}*/
			if (!atomPeopleBand) atomPeopleBand = RegisterWindowMessageW(L"PeopleBand");
			REBARBANDINFOW rbi;
			ZeroMemory(&rbi, sizeof(REBARBANDINFOW));
			rbi.cbSize = sizeof(REBARBANDINFOW);
			rbi.fMask = RBBIM_CHILD;
			SendMessageW(hReBarWindow32, RB_GETBANDINFOW, 0, (LPARAM)&rbi);
			BOOL bIsFirstBandPeopleBand = (GetClassWord(rbi.hwndChild, GCW_ATOM) == atomPeopleBand);
			if (bWeatherAlignment ? !bIsFirstBandPeopleBand : bIsFirstBandPeopleBand)
			{
				int s = 0;
				int k = (int)SendMessageW(hReBarWindow32, RB_GETBANDCOUNT, 0, 0);
				if (bWeatherAlignment)
				{
					for (int i = k - 1; i >= 0; i--)
					{
						if (s == 0)
						{
							ZeroMemory(&rbi, sizeof(REBARBANDINFOW));
							rbi.cbSize = sizeof(REBARBANDINFOW);
							rbi.fMask = RBBIM_CHILD;
							SendMessageW(hReBarWindow32, RB_GETBANDINFOW, i, (LPARAM)&rbi);
							if (rbi.hwndChild && (GetClassWord(rbi.hwndChild, GCW_ATOM) == atomPeopleBand))
							{
								s = 1;
							}
						}
						if (s == 1 && i >= 1)
						{
							SendMessageW(hReBarWindow32, RB_MOVEBAND, i, i - 1);
						}
					}
					SendNotifyMessageW(HWND_BROADCAST, WM_WININICHANGE, 0, (LPARAM)L"TraySettings");
				}
				else
				{
					for (int i = 0; i < k - 1; ++i)
					{
						SendMessageW(hReBarWindow32, RB_MOVEBAND, i, i + 1);
					}
					SendNotifyMessageW(HWND_BROADCAST, WM_WININICHANGE, 0, (LPARAM)L"TraySettings");
				}
			}
			int k = (int)SendMessageW(hReBarWindow32, RB_GETBANDCOUNT, 0, 0);
			for (int i = 0; i < k - 1; ++i)
			{
				ZeroMemory(&rbi, sizeof(REBARBANDINFOW));
				rbi.cbSize = sizeof(REBARBANDINFOW);
				rbi.fMask = RBBIM_CHILD | RBBIM_CHILDSIZE;
				SendMessageW(hReBarWindow32, RB_GETBANDINFOW, i, (LPARAM)&rbi);
				if (rbi.hwndChild && (GetClassWord(rbi.hwndChild, GCW_ATOM) == atomPeopleBand))
				{
					RECT rcpp = { 0, 0, 0, 0 };
					GetClientRect(rbi.hwndChild, &rcpp);
					if (rcpp.right && rcpp.bottom)
					{
						if (bIsTaskbarHorizontal)
						{
							if (rcpp.right - rcpp.left != rbi.cxMinChild) SendMessageW(hReBarWindow32, RB_MINIMIZEBAND, i, 0);
						}
						else
						{
							if (rcpp.bottom - rcpp.top != rbi.cxMinChild) SendMessageW(hReBarWindow32, RB_MINIMIZEBAND, i, 0);
						}
					}
					break;
				}
			}
		}
	}
	if (bWasCalled) return bWasCalled;
	return GetClientRect(hWnd, lpRect);
}

BOOL TaskbarCenter_SHWindowsPolicy(REFIID riid)
{
	if (IsEqualIID(riid, POLID_TurnOffSPIAnimations) && (TaskbarCenter_ShouldCenter(dwOldTaskbarAl) || TaskbarCenter_ShouldCenter(dwMMOldTaskbarAl)))
	{
		DWORD flOldProtect = 0;
		if (!bTaskbarCenterHasPatchedSHWindowsPolicy && *((unsigned char*)_ReturnAddress() + 7) == 0x0F)
		{
			if (*((unsigned char*)_ReturnAddress() + 8) == 0x85 && VirtualProtect((unsigned char*)_ReturnAddress() + 9, 1, PAGE_EXECUTE_READWRITE, &flOldProtect))
			{
				*((unsigned char*)_ReturnAddress() + 9) += 2;
				VirtualProtect((unsigned char*)_ReturnAddress() + 9, 1, flOldProtect, &flOldProtect);
			}
			else if (*((unsigned char*)_ReturnAddress() + 8) == 0x84 && VirtualProtect((unsigned char*)_ReturnAddress() + 13, 2, PAGE_EXECUTE_READWRITE, &flOldProtect))
			{
				*((unsigned char*)_ReturnAddress() + 13) = 0x90;
				*((unsigned char*)_ReturnAddress() + 14) = 0x90;
				VirtualProtect((unsigned char*)_ReturnAddress() + 13, 2, flOldProtect, &flOldProtect);
			}
			bTaskbarCenterHasPatchedSHWindowsPolicy = TRUE;
		}
		return 1;
	}
	return SHWindowsPolicy(riid);
}

} // extern "C"
