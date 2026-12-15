#pragma once
#include "windows.h"

using HMONITOR = void*;
struct WNDCLASSW {
    WNDPROC lpfnWndProc;
    HINSTANCE hInstance;
    HCURSOR hCursor;
    const wchar_t* lpszClassName;
};
struct MONITORINFO { DWORD cbSize; RECT rcMonitor, rcWork; };
struct CREATESTRUCTW { void* lpCreateParams; };
struct PAINTSTRUCT {};
struct MINMAXINFO { POINT ptMinTrackSize; };
struct TRACKMOUSEEVENT { DWORD cbSize, dwFlags; HWND hwndTrack; DWORD dwHoverTime; };
struct WINDOWPLACEMENT { UINT length; UINT showCmd; RECT rcNormalPosition; };
struct XFORM { float eM11, eM12, eM21, eM22, eDx, eDy; };

constexpr UINT WM_DESTROY = 2, WM_PAINT = 15, WM_CLOSE = 16, WM_ENDSESSION = 22, WM_ERASEBKGND = 20,
               WM_SETCURSOR = 32, WM_GETMINMAXINFO = 36, WM_NCCREATE = 129, WM_NCDESTROY = 130,
               WM_NCHITTEST = 132, WM_KEYDOWN = 256, WM_CHAR = 258, WM_SYSKEYDOWN = 260,
               WM_TIMER = 275, WM_MOUSEMOVE = 512, WM_LBUTTONDOWN = 513, WM_LBUTTONUP = 514,
               WM_LBUTTONDBLCLK = 515, WM_RBUTTONDOWN = 516, WM_MOUSEWHEEL = 522, WM_DROPFILES = 563,
               WM_MOUSELEAVE = 675;
constexpr int SW_HIDE = 0, SW_SHOWNORMAL = 1, SW_SHOWMAXIMIZED = 3, SW_SHOW = 5, SW_MINIMIZE = 6, SW_RESTORE = 9;
constexpr UINT SWP_NOSIZE = 1, SWP_NOMOVE = 2, SWP_NOZORDER = 4, SWP_NOACTIVATE = 16, SWP_SHOWWINDOW = 64;
constexpr DWORD WS_POPUP = 0x80000000, WS_OVERLAPPEDWINDOW = 0, WS_EX_TOPMOST = 8, WS_EX_APPWINDOW = 0;
constexpr DWORD MONITOR_DEFAULTTONULL = 0, MONITOR_DEFAULTTONEAREST = 2, SPI_GETWORKAREA = 48, TME_LEAVE = 2;
constexpr int GWLP_WNDPROC = -4, GWLP_USERDATA = -21, HTCLIENT = 1, HTCAPTION = 2,
              GM_ADVANCED = 2, LOGPIXELSX = 88, CF_UNICODETEXT = 13;
constexpr UINT MB_OKCANCEL = 1, MB_ICONERROR = 16, MB_ICONQUESTION = 32, MB_ICONWARNING = 48,
               MB_ICONINFORMATION = 64, MB_DEFBUTTON2 = 256;
constexpr int IDOK = 1, CW_USEDEFAULT = INT_MIN;
constexpr HWND HWND_TOP = nullptr;

inline WORD LOWORD(LPARAM value) { return WORD(value); }
inline LPCWSTR MAKEINTRESOURCEW(int value) { return reinterpret_cast<LPCWSTR>(std::intptr_t(value)); }
inline int MulDiv(int value, int mul, int div) { return int(std::lround(double(value) * mul / div)); }
inline HINSTANCE GetModuleHandleW(LPCWSTR) { return nullptr; }
inline HCURSOR LoadCursorW(HINSTANCE, LPCWSTR id) { return const_cast<wchar_t*>(id); }

BOOL RegisterClassW(const WNDCLASSW*);
BOOL UnregisterClassW(LPCWSTR, HINSTANCE);
HWND CreateWindowExW(DWORD, LPCWSTR, LPCWSTR, DWORD, int, int, int, int, HWND, HANDLE, HINSTANCE, void*);
BOOL DestroyWindow(HWND);
LRESULT DefWindowProcW(HWND, UINT, WPARAM, LPARAM);
LRESULT CallWindowProcW(WNDPROC, HWND, UINT, WPARAM, LPARAM);
LONG_PTR GetWindowLongPtrW(HWND, int);
LONG_PTR SetWindowLongPtrW(HWND, int, LONG_PTR);
BOOL SetPropW(HWND, LPCWSTR, HANDLE);
HANDLE GetPropW(HWND, LPCWSTR);
HANDLE RemovePropW(HWND, LPCWSTR);
BOOL IsWindow(HWND);
BOOL IsWindowVisible(HWND);
BOOL IsWindowEnabled(HWND);
BOOL IsIconic(HWND);
BOOL IsZoomed(HWND);
void ShowWindow(HWND, int);
void SetForegroundWindow(HWND);
void BringWindowToTop(HWND);
void SetFocus(HWND);
BOOL SetWindowPos(HWND, HWND, int, int, int, int, UINT);
BOOL GetWindowPlacement(HWND, WINDOWPLACEMENT*);
BOOL SetWindowPlacement(HWND, const WINDOWPLACEMENT*);
HMONITOR MonitorFromWindow(HWND, DWORD);
HMONITOR MonitorFromRect(const RECT*, DWORD);
BOOL GetMonitorInfoW(HMONITOR, MONITORINFO*);
BOOL SystemParametersInfoW(UINT, UINT, RECT*, UINT);
BOOL InvalidateRect(HWND, const RECT*, BOOL);
BOOL GetClientRect(HWND, RECT*);
BOOL GetCursorPos(POINT*);
BOOL ScreenToClient(HWND, POINT*);
HDC BeginPaint(HWND, PAINTSTRUCT*);
void EndPaint(HWND, PAINTSTRUCT*);
void SetCursor(HCURSOR);
short GetKeyState(int);
inline void SetCapture(HWND) {}  // QWidget already grabs the mouse for the entire press/release sequence.
inline void ReleaseCapture() {}
inline BOOL TrackMouseEvent(TRACKMOUSEEVENT*) { return TRUE; }
inline int GetGraphicsMode(HDC) { return 1; }
inline BOOL GetWorldTransform(HDC, XFORM*) { return FALSE; }
inline int GetDeviceCaps(HDC, int) { return 96; }  // QWidget input and the frame use the same logical pixels.
inline void SetViewportOrgEx(HDC, int, int, POINT* old) { if (old) *old = {}; }
void PostQuitMessage(int);
int MessageBoxW(HWND, LPCWSTR, LPCWSTR, UINT);
BOOL OpenClipboard(HWND);
HANDLE GetClipboardData(UINT);
inline void* GlobalLock(HANDLE handle) { return handle; }
inline void GlobalUnlock(HANDLE) {}
void CloseClipboard();
