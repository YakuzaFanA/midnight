#pragma once
#include <windows.h>

#ifndef interface
#define interface struct
#endif
#define STDMETHOD(method) virtual HRESULT STDMETHODCALLTYPE method
#define STDMETHOD_(type, method) virtual type STDMETHODCALLTYPE method
#define DECLARE_INTERFACE_(name, base) struct name : public base
#define DECLARE_INTERFACE(name) struct name
#define PURE = 0
#define THIS void
#define THIS_

inline constexpr IID IID_IUnknown{0, 0, 0, {0xc0, 0, 0, 0, 0, 0, 0, 0x46}};

struct IUnknown {
    virtual HRESULT WINAPI QueryInterface(REFIID, void**) = 0;
    virtual ULONG WINAPI AddRef() = 0;
    virtual ULONG WINAPI Release() = 0;
};
using LPUNKNOWN = IUnknown*;

constexpr int COINIT_MULTITHREADED = 0;
inline HRESULT CoInitializeEx(void*, int) { return S_OK; }
inline void CoUninitialize() {}
