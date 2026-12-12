#include "CvGameCoreDLLPCH.h"
#include "CvWindowWatch.h"
#include <tlhelp32.h>

// must be included after all other headers
#include "LintFree.h"

#ifdef WIN32

// The game window: borderless fullscreen, and on Linux kept on its monitor.
// Borderless fullscreen is windowed mode at the screen's resolution without the title bar and edges: it looks
// like fullscreen, but Alt+Tab, the taskbar and minimizing work at once and other windows can show over it.
// When the game's settings say windowed at the monitor's resolution, this takes the title bar and edges away from
// the game window and puts it exactly on the monitor (a tiling window manager may have put it anywhere); when they
// say windowed at a smaller size and the window has no title bar (it was borderless or in the game's own
// fullscreen), the title bar comes back and the window goes to the middle of the screen at that size. The game's
// Lua then re-applies the resolution, so that the game draws at the window's new size (BorderlessFullscreen.lua).
// Only when this DLL is loaded with the game (a modpack in the game's DLC folder), as the Lua side: through the
// Mods menu nothing would re-apply the resolution in the menus.
// Linux (Wine): when fullscreen is left and re-entered quickly (switching desktops while the game starts), Wine
// can keep the window's tiled rectangle (below the desktop's bar) while the window is really fullscreen at the
// monitor's corner. Clicks then land a bar's height above the cursor and the bottom of the screen cannot be
// clicked, until a resolution change moves the window. A fullscreen window that is not on its monitor's rectangle
// is moved back; this gives up if the window manager keeps moving the window away (a window tiled on purpose).
// The thread sleeps until the game's display settings are written (the player applied them) or, under Wine, the
// game window moves or comes to the front, and checks once things have settled.

// user32 functions and values that CvGameCoreDLLUtil_Win32Headers.h leaves out (NOUSER)
extern "C" {
	__declspec(dllimport) HWND __stdcall FindWindowExA(HWND hWndParent, HWND hWndChildAfter, const char* lpszClass, const char* lpszWindow);
	__declspec(dllimport) DWORD __stdcall GetWindowThreadProcessId(HWND hWnd, DWORD* lpdwProcessId);
	__declspec(dllimport) int __stdcall GetClassNameA(HWND hWnd, char* lpClassName, int nMaxCount);
	__declspec(dllimport) HWND __stdcall GetForegroundWindow();
	__declspec(dllimport) BOOL __stdcall IsWindowVisible(HWND hWnd);
	__declspec(dllimport) BOOL __stdcall IsIconic(HWND hWnd);
	__declspec(dllimport) LONG __stdcall GetWindowLongA(HWND hWnd, int nIndex);
	__declspec(dllimport) LONG __stdcall SetWindowLongA(HWND hWnd, int nIndex, LONG dwNewLong);
	__declspec(dllimport) BOOL __stdcall GetWindowRect(HWND hWnd, RECT* lpRect);
	__declspec(dllimport) BOOL __stdcall SetWindowPos(HWND hWnd, HWND hWndInsertAfter, int X, int Y, int cx, int cy, UINT uFlags);
	__declspec(dllimport) DWORD __stdcall MsgWaitForMultipleObjects(DWORD nCount, const HANDLE* pHandles, BOOL fWaitAll,
		DWORD dwMilliseconds, DWORD dwWakeMask);
	__declspec(dllimport) BOOL __stdcall PeekMessageA(void* lpMsg, HWND hWnd, UINT wMsgFilterMin, UINT wMsgFilterMax, UINT wRemoveMsg);
}
extern "C" IMAGE_DOS_HEADER __ImageBase;	// this DLL
static const char* const kGameWindowClass = "WinClass_FXS";
static const int kGwlStyle = -16;					// GWL_STYLE
static const int kGwlExStyle = -20;					// GWL_EXSTYLE
static const LONG kWsPopup = (LONG)0x80000000L;		// WS_POPUP
static const LONG kWsCaption = 0x00C00000L;			// WS_CAPTION
static const LONG kWsThickFrame = 0x00040000L;		// WS_THICKFRAME
static const LONG kWsMaximizeBox = 0x00010000L;		// WS_MAXIMIZEBOX
static const LONG kWsSysMenu = 0x00080000L;			// WS_SYSMENU
static const LONG kWsMinimizeBox = 0x00020000L;		// WS_MINIMIZEBOX
// WS_EX_DLGMODALFRAME | WS_EX_WINDOWEDGE | WS_EX_CLIENTEDGE | WS_EX_STATICEDGE
static const LONG kWsExEdges = 0x00000001L | 0x00000100L | 0x00000200L | 0x00020000L;
// SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS
static const UINT kSwpFlags = 0x0004 | 0x0200 | 0x0010 | 0x4000;
static const UINT kSwpFrameChanged = 0x0020;	// SWP_FRAMECHANGED
static const DWORD kQsAllInput = 0x04FF;		// QS_ALLINPUT
static const DWORD kQsSendMessage = 0x0040;		// QS_SENDMESSAGE
static const UINT kPmRemove = 0x0001;			// PM_REMOVE
static const UINT kPmNoRemove = 0x0000;			// PM_NOREMOVE
static const DWORD kSettleMs = 500;		// a move or a fullscreen change comes in several steps

static wchar_t g_wszGraphicsIni[MAX_PATH * 2] = L"";	// the game's display settings
static HANDLE g_hWindowWatchQuit = NULL;
static HANDLE g_hSettingsChange = INVALID_HANDLE_VALUE;	// a file in the display settings' folder was written
static HANDLE g_hWindowWatchThread = NULL;
static bool g_bWindowWatchWine = false;
static bool g_bWindowWatchModpack = false;	// borderless fullscreen and the window changes for it
static bool g_bWindowWatchEvent = false;	// only the watch thread touches it
static DWORD g_dwGameProcess = 0;	// the game window's process: this one, or the game that started the 64-bit patch's server

static bool SameRect(const RECT& a, const RECT& b)
{
	return a.left == b.left && a.top == b.top && a.right == b.right && a.bottom == b.bottom;
}

// Windowed in the game's settings, which the game writes when the player applies them, and at which size
static bool GetWindowedSize(int& iWidth, int& iHeight)
{
	if (g_wszGraphicsIni[0] == L'\0' || GetPrivateProfileIntW(L"UserSettings", L"FullScreen", 1, g_wszGraphicsIni) != 0)
		return false;
	iWidth = (int)GetPrivateProfileIntW(L"UserSettings", L"WindowResX", 0, g_wszGraphicsIni);
	iHeight = (int)GetPrivateProfileIntW(L"UserSettings", L"WindowResY", 0, g_wszGraphicsIni);
	return iWidth > 0 && iHeight > 0;
}

static void LogGameWindow(const char* szWhat, const RECT& rc)
{
	char szMsg[160];
	_snprintf_s(szMsg, _countof(szMsg), _TRUNCATE, "Game window at (%d,%d)-(%d,%d) %s\n",
		(int)rc.left, (int)rc.top, (int)rc.right, (int)rc.bottom, szWhat);
	OutputDebugStringA(szMsg);
}

// This game's window: another copy of the game that runs has a window of the same class
static bool IsGameWindow(HWND hWnd)
{
	char szClass[32];
	DWORD dwProcess = 0;
	return hWnd && GetWindowThreadProcessId(hWnd, &dwProcess) && dwProcess == g_dwGameProcess
		&& GetClassNameA(hWnd, szClass, sizeof(szClass)) > 0 && strcmp(szClass, kGameWindowClass) == 0;
}

static HWND FindGameWindow()
{
	HWND hWnd = NULL;
	while ((hWnd = FindWindowExA(NULL, hWnd, kGameWindowClass, NULL)) != NULL)
	{
		if (IsGameWindow(hWnd))
			return hWnd;
	}
	return NULL;
}

// The process that started this one, 0 if not found
static DWORD GetParentProcessId()
{
	DWORD dwParent = 0;
	HANDLE hSnapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
	if (hSnapshot == INVALID_HANDLE_VALUE)
		return 0;
	PROCESSENTRY32W kEntry;
	kEntry.dwSize = sizeof(kEntry);
	for (BOOL bMore = Process32FirstW(hSnapshot, &kEntry); bMore; bMore = Process32NextW(hSnapshot, &kEntry))
	{
		if (kEntry.th32ProcessID == GetCurrentProcessId())
		{
			dwParent = kEntry.th32ParentProcessID;
			break;
		}
	}
	CloseHandle(hSnapshot);
	return dwParent;
}

// Runs on the watch thread, from PeekMessage: the event is queued there and the game's threads do not wait
static void CALLBACK OnGameWindowEvent(HWINEVENTHOOK, DWORD, HWND hWnd, LONG idObject, LONG idChild, DWORD, DWORD)
{
	if (idObject == OBJID_WINDOW && idChild == CHILDID_SELF && IsGameWindow(hWnd))
		g_bWindowWatchEvent = true;
}

// iMoves: moves in a row that did not hold; dwLastMove: when the last one was made
static void CheckGameWindow(int& iMoves, DWORD& dwLastMove)
{
	HWND hWnd = FindGameWindow();
	if (!hWnd || !IsWindowVisible(hWnd) || IsIconic(hWnd))
		return;
	LONG lStyle = GetWindowLongA(hWnd, kGwlStyle);
	MONITORINFO mi;
	mi.cbSize = sizeof(mi);
	RECT rc;
	if (!GetMonitorInfoA(MonitorFromWindow(hWnd, MONITOR_DEFAULTTONEAREST), &mi) || !GetWindowRect(hWnd, &rc))
		return;
	const int iWidth = mi.rcMonitor.right - mi.rcMonitor.left;
	const int iHeight = mi.rcMonitor.bottom - mi.rcMonitor.top;
	int iWindowWidth = 0, iWindowHeight = 0;
	const bool bWindowed = GetWindowedSize(iWindowWidth, iWindowHeight);
	const bool bBorderless = bWindowed && iWindowWidth == iWidth && iWindowHeight == iHeight;

	if ((lStyle & kWsCaption) == kWsCaption)
	{
		if (!g_bWindowWatchModpack || !bBorderless)
			return; // an ordinary window
		// Borderless. The system menu and the minimize box stay: they draw nothing without a title bar, and the
		// taskbar button minimizes only a window that has them
		SetWindowLongA(hWnd, kGwlStyle, (lStyle & ~(kWsCaption | kWsThickFrame | kWsMaximizeBox)) | kWsPopup);
		SetWindowLongA(hWnd, kGwlExStyle, GetWindowLongA(hWnd, kGwlExStyle) & ~kWsExEdges);
		SetWindowPos(hWnd, NULL, mi.rcMonitor.left, mi.rcMonitor.top, iWidth, iHeight, kSwpFlags | kSwpFrameChanged);
		LogGameWindow("made borderless on its monitor", rc);
		return;
	}

	if (bWindowed && !bBorderless)
	{
		if (!g_bWindowWatchModpack || !(lStyle & kWsPopup))
			return;
		// A window again: the title bar back, and the window at its size in the middle of the screen's free area
		SetWindowLongA(hWnd, kGwlStyle, (lStyle & ~kWsPopup) | kWsCaption | kWsSysMenu | kWsMinimizeBox);
		const int iLeft = std::max((int)mi.rcWork.left, (int)(mi.rcWork.left + mi.rcWork.right - iWindowWidth) / 2);
		const int iTop = std::max((int)mi.rcWork.top, (int)(mi.rcWork.top + mi.rcWork.bottom - iWindowHeight) / 2);
		SetWindowPos(hWnd, NULL, iLeft, iTop, iWindowWidth, iWindowHeight, kSwpFlags | kSwpFrameChanged);
		LogGameWindow("given its title bar back", rc);
		return;
	}

	// Wine: the game's own fullscreen or borderless fullscreen
	if (!g_bWindowWatchWine || !(lStyle & kWsPopup) || GetForegroundWindow() != hWnd)
		return;
	if (SameRect(rc, mi.rcMonitor))
	{
		if (GetTickCount() - dwLastMove > 10000)
			iMoves = 0; // the last move held
		return;
	}
	if (iMoves >= 2)
		return; // the window manager keeps it there
	++iMoves;
	dwLastMove = GetTickCount();
	LogGameWindow("(Wine, fullscreen) moved back to its monitor", rc);
	// Asynchronous: this thread never waits for the game's busy main thread
	SetWindowPos(hWnd, NULL, mi.rcMonitor.left, mi.rcMonitor.top, iWidth, iHeight, kSwpFlags);
}

static DWORD WINAPI WindowWatchThread(LPVOID)
{
	// Only under Wine, which moves the window on its own, and only for the game window's process (in the 64-bit patch
	// not this one). (Windows sends a move event for every mouse move.)
	HWINEVENTHOOK hMoveHook = NULL, hFrontHook = NULL;
	if (g_bWindowWatchWine)
	{
		hMoveHook = SetWinEventHook(EVENT_OBJECT_LOCATIONCHANGE, EVENT_OBJECT_LOCATIONCHANGE, NULL, OnGameWindowEvent, g_dwGameProcess, 0, WINEVENT_OUTOFCONTEXT);
		hFrontHook = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, NULL, OnGameWindowEvent, g_dwGameProcess, 0, WINEVENT_OUTOFCONTEXT);
	}
	HANDLE aWait[2] = { g_hWindowWatchQuit, g_hSettingsChange };
	const DWORD nWait = g_hSettingsChange != INVALID_HANDLE_VALUE ? 2 : 1;
	int iMoves = 0;
	DWORD dwLastMove = 0;
	bool bCheckDue = true; // once at the start: the window may need it already
	DWORD dwCheckAt = GetTickCount() + kSettleMs;
	for (;;)
	{
		DWORD dwWait = INFINITE;
		if (bCheckDue)
		{
			LONG lLeft = (LONG)(dwCheckAt - GetTickCount());
			dwWait = lLeft > 0 ? (DWORD)lLeft : 0;
		}
		DWORD dwResult = MsgWaitForMultipleObjects(nWait, aWait, FALSE, dwWait, kQsAllInput);
		if (dwResult == WAIT_OBJECT_0 || dwResult == WAIT_FAILED)
			break;
		if (nWait == 2 && dwResult == WAIT_OBJECT_0 + 1)
		{
			FindNextChangeNotification(g_hSettingsChange);
			g_bWindowWatchEvent = true;
		}
		ULONG_PTR aMsg[8]; // room for a MSG (28 bytes, 48 in 64-bit); the thread has no windows, so nothing is dispatched
		while (PeekMessageA(aMsg, NULL, 0, 0, kPmRemove))
			;
		if (g_bWindowWatchEvent)
		{
			g_bWindowWatchEvent = false;
			bCheckDue = true;
			dwCheckAt = GetTickCount() + kSettleMs;
		}
		else if (bCheckDue && (LONG)(dwCheckAt - GetTickCount()) <= 0)
		{
			bCheckDue = false;
			CheckGameWindow(iMoves, dwLastMove);
		}
	}
	if (hMoveHook)
		UnhookWinEvent(hMoveHook);
	if (hFrontHook)
		UnhookWinEvent(hFrontHook);
	return 0;
}

void StartWindowWatch(const wchar_t* wszConfigIni)
{
	if (g_hWindowWatchThread)
		return;
	HMODULE hNt = GetModuleHandleA("ntdll.dll");
	g_bWindowWatchWine = hNt && GetProcAddress(hNt, "wine_get_version");
	// Beside config.ini; the DirectX 9 EXE has its own file. In the 64-bit patch this runs in the patch's
	// server, and the game is the DirectX 11 EXE
	wchar_t wszExe[MAX_PATH];
	const DWORD dwExeLen = GetModuleFileNameW(NULL, wszExe, MAX_PATH);
	const bool bDX9 = dwExeLen >= 17 && dwExeLen < MAX_PATH && _wcsicmp(wszExe + dwExeLen - 17, L"CivilizationV.exe") == 0;
	// Loaded with the game: from the game's DLC folder (in the 64-bit patch, the patch's server loads it from there)
	wchar_t wszDll[MAX_PATH];
	const DWORD dwDllLen = GetModuleFileNameW((HMODULE)&__ImageBase, wszDll, MAX_PATH);
	g_bWindowWatchModpack = false;
	if (dwDllLen > 0 && dwDllLen < MAX_PATH)
	{
		_wcslwr_s(wszDll, MAX_PATH);
		g_bWindowWatchModpack = wcsstr(wszDll, L"\\assets\\dlc\\") != NULL;
	}
	if (!g_bWindowWatchWine && !g_bWindowWatchModpack)
		return; // nothing to do
	// The game window's process: this one, or in the 64-bit patch the game, which started the patch's server
	const wchar_t* wszExeName = wszExe + (dwExeLen < MAX_PATH ? dwExeLen : 0);
	while (wszExeName > wszExe && wszExeName[-1] != L'\\' && wszExeName[-1] != L'/')
		wszExeName--;
	const bool bGameExe = dwExeLen > 0 && dwExeLen < MAX_PATH && _wcsnicmp(wszExeName, L"CivilizationV", 13) == 0;
	g_dwGameProcess = bGameExe ? GetCurrentProcessId() : GetParentProcessId();
	if (g_dwGameProcess == 0)
		return;
	if (wszConfigIni && wcscpy_s(g_wszGraphicsIni, _countof(g_wszGraphicsIni), wszConfigIni) == 0)
	{
		size_t iDir = wcslen(g_wszGraphicsIni);
		while (iDir > 0 && g_wszGraphicsIni[iDir - 1] != L'\\' && g_wszGraphicsIni[iDir - 1] != L'/')
			iDir--;
		g_wszGraphicsIni[iDir] = L'\0';
		if (g_bWindowWatchModpack)
			g_hSettingsChange = FindFirstChangeNotificationW(g_wszGraphicsIni, FALSE, FILE_NOTIFY_CHANGE_LAST_WRITE);
		if (wcscat_s(g_wszGraphicsIni, _countof(g_wszGraphicsIni), bDX9 ? L"GraphicsSettingsDX9.ini" : L"GraphicsSettingsDX11.ini") != 0)
			g_wszGraphicsIni[0] = L'\0';
	}
	g_hWindowWatchQuit = CreateEvent(NULL, TRUE, FALSE, NULL);
	if (g_hWindowWatchQuit)
		g_hWindowWatchThread = CreateThread(NULL, 64 * 1024, WindowWatchThread, NULL, 0, NULL);
}

// Before the DLL unloads: the thread's code lives in this DLL
void StopWindowWatch()
{
	if (g_hWindowWatchThread)
	{
		SetEvent(g_hWindowWatchQuit);
		// Changing the style of a window of this thread makes the watch thread wait for this thread: keep
		// handling such messages until it ends
		const DWORD dwEnd = GetTickCount() + 5000;
		for (;;)
		{
			LONG lLeft = (LONG)(dwEnd - GetTickCount());
			if (lLeft <= 0 || MsgWaitForMultipleObjects(1, &g_hWindowWatchThread, FALSE, (DWORD)lLeft, kQsSendMessage) != WAIT_OBJECT_0 + 1)
				break;
			ULONG_PTR aMsg[8];
			PeekMessageA(aMsg, NULL, 0, 0, kPmNoRemove); // handles the messages sent to this thread
		}
		CloseHandle(g_hWindowWatchThread);
		g_hWindowWatchThread = NULL;
	}
	if (g_hWindowWatchQuit)
	{
		CloseHandle(g_hWindowWatchQuit);
		g_hWindowWatchQuit = NULL;
	}
	if (g_hSettingsChange != INVALID_HANDLE_VALUE)
	{
		FindCloseChangeNotification(g_hSettingsChange);
		g_hSettingsChange = INVALID_HANDLE_VALUE;
	}
}

#endif // WIN32
