#pragma once

#include <QByteArray>
#include <QCoreApplication>
#include <QFileInfo>
#include <QString>
#include <algorithm>
#include <chrono>
#include <climits>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <ctime>
#include <cwchar>
#include <cwctype>
#include <filesystem>
#include <iterator>

template<size_t N, class... Args>
inline int swprintf_s(wchar_t (&buffer)[N], const wchar_t* format, Args... args)
{
    return std::swprintf(buffer, N, format, args...);
}

class QImage;
class QWidget;
using HDC = QImage*;
using HWND = QWidget*;
using BOOL = int;
using WCHAR = wchar_t;
using PWSTR = wchar_t*;
using LPWSTR = wchar_t*;
using LPCWSTR = const wchar_t*;
using LPSTR = char*;
using LPCSTR = const char*;
using LPVOID = void*;
using HRESULT = std::int32_t;
using ULONG = std::uint32_t;
using INT64 = std::int64_t;
using LONGLONG = long long;
using LONG_PTR = std::intptr_t;
using LPARAM = LONG_PTR;
using LRESULT = LONG_PTR;
using UINT_PTR = std::uintptr_t;
using WPARAM = UINT_PTR;
using HANDLE = void*;
using HINSTANCE = void*;
using HMODULE = void*;
using HICON = void*;
using HBITMAP = void*;
using HCURSOR = void*;
using HDROP = void*;
using COLORREF = std::uint32_t;
#define WINAPI
#define CALLBACK
#define STDMETHODCALLTYPE
#define __stdcall
#define __declspec(x)
using BYTE = unsigned char;
using byte = unsigned char;
using WORD = std::uint16_t;
using DWORD = std::uint32_t;
using UINT = unsigned int;
using INT = int;
using LONG = int;
using DOUBLE = double;
using VOID = void;
using ULONGLONG = std::uint64_t;
using ULONG_PTR = std::uintptr_t;
using DWORD_PTR = ULONG_PTR;
struct GUID {
    std::uint32_t Data1;
    std::uint16_t Data2, Data3;
    std::uint8_t Data4[8];
    bool operator==(const GUID&) const = default;
};
using IID = GUID;
using CLSID = GUID;
using REFGUID = const GUID&;
using REFIID = const IID&;
using REFCLSID = const CLSID&;
using WNDPROC = LRESULT (*)(HWND, UINT, WPARAM, LPARAM);
struct POINT { LONG x, y; };
struct RECT { LONG left, top, right, bottom; };
struct SIZE { LONG cx, cy; };
struct RGBQUAD { BYTE rgbBlue, rgbGreen, rgbRed, rgbReserved; };
struct VARIANT {};
struct FILETIME { DWORD dwLowDateTime, dwHighDateTime; };
struct WIN32_FILE_ATTRIBUTE_DATA {
    DWORD dwFileAttributes;
    FILETIME ftLastWriteTime;
};

constexpr int MAX_PATH = 4096, TRUE = 1, FALSE = 0, CP_UTF8 = 65001;
constexpr int CSTR_LESS_THAN = 1, CSTR_EQUAL = 2, CSTR_GREATER_THAN = 3;
constexpr int VK_BACK = 8, VK_RETURN = 13, VK_SHIFT = 16, VK_CONTROL = 17, VK_ESCAPE = 27,
              VK_SPACE = 32, VK_DELETE = 46, VK_F4 = 115;
constexpr UINT WM_APP = 0x8000;
constexpr DWORD FILE_ATTRIBUTE_DIRECTORY = 16, INVALID_FILE_ATTRIBUTES = ~DWORD(0);
constexpr DWORD MOVEFILE_REPLACE_EXISTING = 1, ERROR_CLASS_ALREADY_EXISTS = 1410;
constexpr int GetFileExInfoStandard = 0;
constexpr HRESULT S_OK = 0, S_FALSE = 1;
constexpr HRESULT E_NOTIMPL = HRESULT(0x80004001), E_NOINTERFACE = HRESULT(0x80004002),
                  E_POINTER = HRESULT(0x80004003), E_FAIL = HRESULT(0x80004005),
                  E_INVALIDARG = HRESULT(0x80070057);
inline bool SUCCEEDED(HRESULT hr) { return hr >= 0; }
inline bool FAILED(HRESULT hr) { return hr < 0; }
inline HRESULT HRESULT_FROM_WIN32(DWORD error) { return error ? HRESULT(0x80070000 | (error & 0xffff)) : S_OK; }
#define INVALID_HANDLE_VALUE reinterpret_cast<HANDLE>(-1)

BOOL PostMessageW(HWND, UINT, WPARAM, LPARAM);
using TIMERPROC = void (*)(HWND, UINT, UINT_PTR, DWORD);
UINT_PTR SetTimer(HWND, UINT_PTR, UINT, TIMERPROC);
BOOL KillTimer(HWND, UINT_PTR);

inline bool IsRectEmpty(const RECT* r) { return r->right <= r->left || r->bottom <= r->top; }
inline bool PtInRect(const RECT* r, POINT p)
{
    return p.x >= r->left && p.x < r->right && p.y >= r->top && p.y < r->bottom;
}
inline bool IntersectRect(RECT* dst, const RECT* a, const RECT* b)
{
    RECT r{std::max(a->left, b->left), std::max(a->top, b->top),
           std::min(a->right, b->right), std::min(a->bottom, b->bottom)};
    *dst = IsRectEmpty(&r) ? RECT{} : r;
    return !IsRectEmpty(dst);
}

inline ULONGLONG GetTickCount64()
{
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}
inline int localtime_s(std::tm* out, const std::time_t* value)
{
    return localtime_r(value, out) ? 0 : 1;
}
inline int _wtoi(const wchar_t* text)
{
    return int(std::clamp(std::wcstol(text, nullptr, 10), long(INT_MIN), long(INT_MAX)));
}
inline int CompareStringOrdinal(const wchar_t* a, int n, const wchar_t* b, int m, int ignoreCase)
{
    const int result = QString::fromWCharArray(a, n).compare(QString::fromWCharArray(b, m),
        ignoreCase ? Qt::CaseInsensitive : Qt::CaseSensitive);
    return result < 0 ? CSTR_LESS_THAN : result > 0 ? CSTR_GREATER_THAN : CSTR_EQUAL;
}
inline int MultiByteToWideChar(UINT, DWORD, const char* src, int len, wchar_t* out, int capacity)
{
    auto result = QString::fromUtf8(src, len).toStdWString();
    if (len == -1)
        result.push_back(L'\0');
    if (!out)
        return int(result.size());
    if (capacity < int(result.size()))
        return 0;
    std::copy(result.begin(), result.end(), out);
    return int(result.size());
}
inline int WideCharToMultiByte(UINT, DWORD, const wchar_t* src, int len, char* out, int capacity,
                               const char*, void*)
{
    auto result = QString::fromWCharArray(src, len).toUtf8();
    if (len == -1)
        result.append('\0');
    if (!out)
        return int(result.size());
    if (capacity < result.size())
        return 0;
    std::copy(result.begin(), result.end(), out);
    return int(result.size());
}
inline DWORD GetEnvironmentVariableW(const wchar_t* name, wchar_t* out, DWORD capacity)
{
    const auto key = QString::fromWCharArray(name).toUtf8();
    const auto value = qgetenv(key == "USERNAME" ? "USER" : key.constData());
    if (value.isNull())
        return 0;
    const auto result = QString::fromUtf8(value).toStdWString();
    if (!out || capacity <= result.size())
        return DWORD(result.size() + 1);
    std::copy_n(result.c_str(), result.size() + 1, out);
    return DWORD(result.size());
}
inline DWORD GetModuleFileNameW(void*, wchar_t* out, DWORD capacity)
{
    const auto path = QCoreApplication::applicationFilePath().toStdWString();
    auto size = std::min<std::size_t>(path.size(), capacity);
    std::copy_n(path.begin(), size, out);
    if (size < capacity)
        out[size] = 0;
    return DWORD(size);
}
BOOL GetFileAttributesExW(const wchar_t*, int, WIN32_FILE_ATTRIBUTE_DATA*);
int CompareFileTime(const FILETIME*, const FILETIME*);
inline DWORD GetFileAttributesW(const wchar_t* path)
{
    const QFileInfo file(QString::fromWCharArray(path));
    if (!file.exists())
        return INVALID_FILE_ATTRIBUTES;
    return file.isDir() ? FILE_ATTRIBUTE_DIRECTORY : 0;
}
inline bool MoveFileExW(const wchar_t* src, const wchar_t* dst, DWORD)
{
    std::error_code error;
    std::filesystem::rename(QString::fromWCharArray(src).toStdString(),
                            QString::fromWCharArray(dst).toStdString(), error);
    return !error;
}
inline bool DeleteFileW(const wchar_t* path)
{
    std::error_code error;
    return std::filesystem::remove(QString::fromWCharArray(path).toStdString(), error);
}
