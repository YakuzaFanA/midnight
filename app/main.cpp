// Midnight as its own Windows app: the window, and the services plugin.cpp and ui_aimp.cpp ask their host for.
#include "bundle.h"
#include "data_dir.h"
#include "player.h"

#include <dwmapi.h>
#include <shellapi.h>
#include <shlobj.h>
#include <windowsx.h>

#include "apiGUI.h"
#include "apiMenu.h"
#include "apiPlugin.h"
#include "app_service.h"
#include "media_controls.h"

extern "C" HRESULT WINAPI AIMPPluginGetHeader(IAIMPPlugin** header);

namespace {

const wchar_t kWindowClass[] = L"MidnightPlayer";
const UINT kMediaMessage = WM_APP + 3;
const UINT_PTR kTickTimer = Player::kTickTimer;

#define FIXED_OBJECT(...)                                                       \
    HRESULT WINAPI QueryInterface(REFIID id, LPVOID* object) override           \
    {                                                                           \
        *object = (id == IID_IUnknown || __VA_ARGS__) ? (void*)this : nullptr;  \
        return *object ? S_OK : E_NOINTERFACE;                                  \
    }                                                                           \
    ULONG WINAPI AddRef() override { return 1; }                                \
    ULONG WINAPI Release() override { return 1; }

Player* g_player;

struct Window : IAIMPUIForm {
    HWND handle = nullptr;
    IAIMPUIFormEvents* form = nullptr;
    IAIMPUIKeyboardEvents* keys = nullptr;
    IAIMPUIDrawEvents* draw = nullptr;
    IAIMPUIMouseEvents* mouse = nullptr;
    IAIMPUIMouseWheelEvents* wheel = nullptr;
    bool tracking = false;

    FIXED_OBJECT(id == IID_IAIMPUIForm)
    void WINAPI BeginUpdate() override {}
    void WINAPI EndUpdate() override {}
    HRESULT WINAPI SetValueAsInt32(int id, int value) override
    {
        if (id == AIMPUI_CONTROL_PROPID_VISIBLE && value && !IsWindowVisible(handle)) {
            WINDOWPLACEMENT place{sizeof place};
            GetWindowPlacement(handle, &place);
            RECT r{};
            int maximized = 0;
            if (swscanf_s(g_player->window_place.c_str(), L"%ld %ld %ld %ld %d", &r.left, &r.top, &r.right, &r.bottom,
                          &maximized) == 5 &&
                r.right - r.left >= 400 && r.bottom - r.top >= 300 && MonitorFromRect(&r, MONITOR_DEFAULTTONULL)) {
                place.rcNormalPosition = r;
                place.showCmd = maximized ? SW_SHOWMAXIMIZED : SW_SHOWNORMAL;
                SetWindowPlacement(handle, &place);
            } else {
                ShowWindow(handle, SW_SHOWNORMAL);
            }
        }
        return S_OK;
    }
    HRESULT WINAPI SetPlacement(TAIMPUIControlPlacement place) override
    {
        const RECT& r = place.Bounds;
        SetWindowPos(handle, nullptr, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_NOZORDER | SWP_NOACTIVATE);
        return S_OK;
    }
    HRESULT WINAPI SetValueAsObject(int, IUnknown*) override { return S_OK; }
    HRESULT WINAPI Invalidate() override { return InvalidateRect(handle, nullptr, FALSE) ? S_OK : E_FAIL; }
    int WINAPI GetControlCount() override { return 0; }
    HWND WINAPI GetHandle() override { return handle; }
    BOOL WINAPI HasHandle() override { return handle != nullptr; }
    HRESULT WINAPI SetFocus() override { ::SetFocus(handle); return S_OK; }
    HRESULT WINAPI Close() override { PostMessageW(handle, WM_CLOSE, 0, 0); return S_OK; }
    HRESULT WINAPI Localize() override { return S_OK; }
    HRESULT WINAPI Release(BOOL) override { return S_OK; }
    int WINAPI ShowModal() override { return 0; }
    NOT_USED(HRESULT WINAPI Reset())
    NOT_USED(HRESULT WINAPI GetValueAsFloat(int, double*))
    NOT_USED(HRESULT WINAPI GetValueAsInt32(int, int*))
    NOT_USED(HRESULT WINAPI GetValueAsInt64(int, INT64*))
    NOT_USED(HRESULT WINAPI GetValueAsObject(int, REFIID, void**))
    NOT_USED(HRESULT WINAPI SetValueAsFloat(int, const double))
    NOT_USED(HRESULT WINAPI SetValueAsInt64(int, const INT64))
    NOT_USED(HRESULT WINAPI GetPlacement(TAIMPUIControlPlacement*))
    NOT_USED(HRESULT WINAPI GetPlacementConstraints(TAIMPUIControlPlacementConstraints*))
    NOT_USED(HRESULT WINAPI SetPlacementConstraints(TAIMPUIControlPlacementConstraints))
    NOT_USED(HRESULT WINAPI ClientToScreen(POINT*))
    NOT_USED(HRESULT WINAPI ScreenToClient(POINT*))
    NOT_USED(HRESULT WINAPI PaintTo(HCANVAS, int, int))
    NOT_USED(HRESULT WINAPI GetControl(int, REFIID, void**))
    NOT_USED(HRESULT WINAPI GetFocusedControl(IAIMPUIWinControl**))
} g_window;

// The canvas fills the window, so it is the window.
struct Canvas : IAIMPUIPaintBox {
    FIXED_OBJECT(id == IID_IAIMPUIPaintBox)
    void WINAPI BeginUpdate() override {}
    void WINAPI EndUpdate() override {}
    HRESULT WINAPI SetPlacement(TAIMPUIControlPlacement) override { return S_OK; }
    HRESULT WINAPI Invalidate() override { return g_window.Invalidate(); }
    NOT_USED(HRESULT WINAPI Reset())
    NOT_USED(HRESULT WINAPI GetValueAsFloat(int, double*))
    NOT_USED(HRESULT WINAPI GetValueAsInt32(int, int*))
    NOT_USED(HRESULT WINAPI GetValueAsInt64(int, INT64*))
    NOT_USED(HRESULT WINAPI GetValueAsObject(int, REFIID, void**))
    NOT_USED(HRESULT WINAPI SetValueAsFloat(int, const double))
    NOT_USED(HRESULT WINAPI SetValueAsInt32(int, int))
    NOT_USED(HRESULT WINAPI SetValueAsInt64(int, const INT64))
    NOT_USED(HRESULT WINAPI SetValueAsObject(int, IUnknown*))
    NOT_USED(HRESULT WINAPI GetPlacement(TAIMPUIControlPlacement*))
    NOT_USED(HRESULT WINAPI GetPlacementConstraints(TAIMPUIControlPlacementConstraints*))
    NOT_USED(HRESULT WINAPI SetPlacementConstraints(TAIMPUIControlPlacementConstraints))
    NOT_USED(HRESULT WINAPI ClientToScreen(POINT*))
    NOT_USED(HRESULT WINAPI ScreenToClient(POINT*))
    NOT_USED(HRESULT WINAPI PaintTo(HCANVAS, int, int))
} g_canvas;

IAIMPPlugin* g_midnight;

void Shutdown()
{
    if (!g_midnight)
        return;
    g_midnight->Finalize();
    g_midnight = nullptr;
    g_player->hook = nullptr;
    g_player->Save();
}

LRESULT CALLBACK WindowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
{
    Window& w = g_window;
    int x = GET_X_LPARAM(lParam), y = GET_Y_LPARAM(lParam);
    WORD modifiers = (GetKeyState(VK_CONTROL) < 0 ? AIMPUI_FLAGS_MOD_CTRL : 0) | (GetKeyState(VK_SHIFT) < 0 ? AIMPUI_FLAGS_MOD_SHIFT : 0);
    switch (message) {
    case WM_PAINT: {
        PAINTSTRUCT paint;
        HDC dc = BeginPaint(hwnd, &paint);
        RECT area;
        GetClientRect(hwnd, &area);
        if (w.draw)
            w.draw->OnDraw(&g_canvas, dc, area);
        EndPaint(hwnd, &paint);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_GETMINMAXINFO:
        reinterpret_cast<MINMAXINFO*>(lParam)->ptMinTrackSize = {760, 520};
        return 0;
    case WM_LBUTTONDOWN:
    case WM_RBUTTONDOWN:
        if (message == WM_LBUTTONDOWN)
            SetCapture(hwnd);
        if (w.mouse)
            w.mouse->OnMouseDown(&g_canvas, message == WM_LBUTTONDOWN ? umbLeft : umbRight, x, y, modifiers);
        return 0;
    case WM_LBUTTONDBLCLK:
        SetCapture(hwnd);
        if (w.mouse)
            w.mouse->OnMouseDoubleClick(&g_canvas, umbLeft, x, y, modifiers);
        return 0;
    case WM_LBUTTONUP:
        ReleaseCapture();
        if (w.mouse)
            w.mouse->OnMouseUp(&g_canvas, umbLeft, x, y, modifiers);
        return 0;
    case WM_MOUSEMOVE:
        if (!w.tracking) {
            TRACKMOUSEEVENT track{sizeof track, TME_LEAVE, hwnd};
            w.tracking = TrackMouseEvent(&track) != FALSE;
        }
        if (w.mouse)
            w.mouse->OnMouseMove(&g_canvas, x, y, modifiers);
        return 0;
    case WM_MOUSELEAVE:
        w.tracking = false;
        if (w.mouse)
            w.mouse->OnMouseLeave(&g_canvas);
        return 0;
    case WM_MOUSEWHEEL:
        if (w.wheel)
            w.wheel->OnMouseWheel(&g_canvas, GET_WHEEL_DELTA_WPARAM(wParam), x, y, modifiers);
        return 0;
    case WM_KEYDOWN: {
        WORD key = (WORD)wParam;
        if (w.keys)
            w.keys->OnKeyDown(&w, &key, modifiers);
        return 0;
    }
    case WM_CHAR: {
        WCHAR key = (WCHAR)wParam;
        if (w.keys)
            w.keys->OnKeyPress(&w, &key);
        return 0;
    }
    case WM_TIMER:
        if (wParam == kTickTimer)
            g_player->Tick();
        return 0;
    case Player::kAudioMessage:
        g_player->OnAudio(wParam, lParam);
        return 0;
    case Player::kRefreshNextMessage:
        g_player->RefreshNext();
        return 0;
    case Player::kTagsReadyMessage:
        g_player->TagsReady();
        return 0;
    case kMediaMessage:
        if (wParam == media_controls::kNext)
            g_player->Next();
        else if (wParam == media_controls::kPrevious)
            g_player->Previous();
        else if ((wParam == media_controls::kPause) == (g_player->GetState() == AIMP_PLAYER_STATE_PLAYING))
            g_player->TogglePlay();
        return 0;
    case WM_CLOSE: {
        BOOL close = TRUE;
        if (w.form)
            w.form->OnCloseQuery(&w, &close);
        if (close)
            DestroyWindow(hwnd);
        return 0;
    }
    case WM_ENDSESSION:
        if (wParam) {  // Windows ends the app right after this: close the normal way first
            DestroyWindow(hwnd);
            Shutdown();
        }
        return 0;
    case WM_DESTROY: {
        WINDOWPLACEMENT place{sizeof place};
        GetWindowPlacement(hwnd, &place);
        const RECT& r = place.rcNormalPosition;
        wchar_t text[80];
        swprintf_s(text, L"%ld %ld %ld %ld %d", r.left, r.top, r.right, r.bottom, IsZoomed(hwnd) ? 1 : 0);
        g_player->window_place = text;
        if (w.form)
            w.form->OnDestroyed(&w);
        w.draw = nullptr;
        w.mouse = nullptr;
        w.wheel = nullptr;
        w.keys = nullptr;
        PostQuitMessage(0);
        return 0;
    }
    }
    return DefWindowProcW(hwnd, message, wParam, lParam);
}

struct Interface : IAIMPServiceUI {
    FIXED_OBJECT(id == IID_IAIMPServiceUI)
    HRESULT WINAPI CreateForm(HWND, LongWord, IAIMPString*, IUnknown* events, IAIMPUIForm** form) override
    {
        events->QueryInterface(IID_IAIMPUIFormEvents, (void**)&g_window.form);
        events->QueryInterface(IID_IAIMPUIKeyboardEvents, (void**)&g_window.keys);
        *form = &g_window;
        return S_OK;
    }
    HRESULT WINAPI CreateControl(IAIMPUIForm*, IAIMPUIWinControl*, IAIMPString*, IUnknown* events, REFIID id, void** control) override
    {
        if (id != IID_IAIMPUIPaintBox)
            return E_NOINTERFACE;
        events->QueryInterface(IID_IAIMPUIDrawEvents, (void**)&g_window.draw);
        events->QueryInterface(IID_IAIMPUIMouseEvents, (void**)&g_window.mouse);
        events->QueryInterface(IID_IAIMPUIMouseWheelEvents, (void**)&g_window.wheel);
        *control = static_cast<IAIMPUIPaintBox*>(&g_canvas);
        return S_OK;
    }
    NOT_USED(HRESULT WINAPI CreateObject(IAIMPUIForm*, IUnknown*, REFIID, void**))
} g_interface;

struct Dispatcher : IAIMPServiceMessageDispatcher, IAIMPMessageHook {
    IAIMPMessageHook* plugin = nullptr;
    HRESULT WINAPI QueryInterface(REFIID, LPVOID* object) override { *object = nullptr; return E_NOINTERFACE; }
    ULONG WINAPI AddRef() override { return 1; }
    ULONG WINAPI Release() override { return 1; }

    // From the player to Midnight, and on to Windows' media controls
    void WINAPI CoreMessage(LongWord message, int param1, void* param2, HRESULT* result) override
    {
        if (plugin)
            plugin->CoreMessage(message, param1, param2, result);
        if (message == AIMP_MSG_EVENT_STREAM_START || message == AIMP_MSG_EVENT_STREAM_START_SUBTRACK ||
            message == AIMP_MSG_EVENT_PLAYER_STATE || message == AIMP_MSG_EVENT_PLAYING_FILE_INFO) {
            PlaylistEntry* song = g_player->current();
            media_controls::Update(song ? g_player->Info(song->path) : TrackItem{}, g_player->GetState());
        }
    }

    // From Midnight to the player
    HRESULT WINAPI Send(LongWord message, int param1, void* param2) override
    {
        Player& p = *g_player;
        if (message == AIMP_MSG_CMD_NEXT)
            p.Next();
        else if (message == AIMP_MSG_CMD_PREV)
            p.Previous();
        else if (message == AIMP_MSG_CMD_PLAYPAUSE)
            p.TogglePlay();
        else if (message == AIMP_MSG_CMD_QUIT)
            return S_OK;  // closing the window ends the app
        else {
            bool* value = message == AIMP_MSG_PROPERTY_SHUFFLE       ? &p.settings.shuffle
                          : message == AIMP_MSG_PROPERTY_REPEAT      ? &p.settings.repeat
                          : message == AIMP_MSG_PROPERTY_CROSSMIXING ? &p.settings.crossfade
                          : message == AIMP_MSG_PROPERTY_EQUALIZER   ? &p.settings.equalizer
                                                                     : nullptr;
            if (!value || !param2)
                return E_NOTIMPL;
            BOOL& wanted = *static_cast<BOOL*>(param2);
            if (param1 == AIMP_MSG_PROPVALUE_GET)
                wanted = *value;
            else if (value == &p.settings.shuffle)
                p.SetShuffle(wanted != FALSE);
            else if (value == &p.settings.repeat)
                p.SetRepeat(wanted != FALSE);
            else {
                *value = wanted != FALSE;
                p.ApplySettings();
            }
        }
        return S_OK;
    }
    LongWord WINAPI Register(TChar*) override { return 0; }
    HRESULT WINAPI Hook(IAIMPMessageHook* hook) override { plugin = hook; return S_OK; }
    HRESULT WINAPI Unhook(IAIMPMessageHook*) override { plugin = nullptr; return S_OK; }
} g_dispatcher;

// Midnight opens from a menu item in AIMP; here the app opens it at once.
struct MenuItem : IAIMPMenuItem {
    IAIMPActionEvent* open = nullptr;
    FIXED_OBJECT(id == IID_IAIMPMenuItem)
    void WINAPI BeginUpdate() override {}
    void WINAPI EndUpdate() override {}
    HRESULT WINAPI SetValueAsObject(int id, IUnknown* value) override
    {
        return id == AIMP_MENUITEM_PROPID_EVENT && value ? value->QueryInterface(IID_IAIMPActionEvent, (void**)&open) : S_OK;
    }
    NOT_USED(HRESULT WINAPI Reset())
    NOT_USED(HRESULT WINAPI GetValueAsFloat(int, double*))
    NOT_USED(HRESULT WINAPI GetValueAsInt32(int, int*))
    NOT_USED(HRESULT WINAPI GetValueAsInt64(int, INT64*))
    NOT_USED(HRESULT WINAPI GetValueAsObject(int, REFIID, void**))
    NOT_USED(HRESULT WINAPI SetValueAsFloat(int, const double))
    NOT_USED(HRESULT WINAPI SetValueAsInt32(int, int))
    NOT_USED(HRESULT WINAPI SetValueAsInt64(int, const INT64))
    NOT_USED(HRESULT WINAPI DeleteChildren())
} g_menuItem;

struct Menus : IAIMPServiceMenuManager {
    FIXED_OBJECT(id == IID_IAIMPServiceMenuManager)
    HRESULT WINAPI GetBuiltIn(int, IAIMPMenuItem** item) override { *item = &g_menuItem; return S_OK; }
    NOT_USED(HRESULT WINAPI GetByID(IAIMPString*, IAIMPMenuItem**))
} g_menus;

// "Start with Windows" is the usual per-user Run entry
const wchar_t kRunKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";

struct AppSettings : IMidnightApp {
    FIXED_OBJECT(id == IID_IMidnightApp)
    void ReadSettings(SettingsState& s) override
    {
        s.ownPlayer = true;
        s.exclusive = g_player->settings.exclusive;
        s.exclusiveAvailable = g_player->ExclusiveAvailable();
        s.exclusiveActive = g_player->ExclusiveActive();
        s.crossfadeSeconds = g_player->settings.crossfadeSeconds;
        s.levelling = g_player->settings.levelling;
        s.visualizerSync = g_player->settings.visualizerSync;
        s.bands = g_player->settings.bands;
        s.startWithWindows = RegGetValueW(HKEY_CURRENT_USER, kRunKey, L"Midnight", RRF_RT_REG_SZ, nullptr, nullptr, nullptr) == ERROR_SUCCESS;
    }
    std::array<float, 32> Spectrum() override { return g_player->Spectrum(); }
    int Waveform(float* stereo, int frames) override { return g_player->Waveform(stereo, frames); }
    bool ReadTrackInfo(const std::wstring& path, TrackItem& track) override
    {
        bool ready;
        track = g_player->Info(path, &ready);
        return ready;
    }
    void ApplySettings(const SettingsState& s) override
    {
        PlayerSettings& p = g_player->settings;
        p.crossfadeSeconds = s.crossfadeSeconds;
        p.levelling = s.levelling;
        p.visualizerSync = s.visualizerSync;
        p.bands = s.bands;
        p.equalizer = s.equalizer;
        const bool exclusiveChanged = s.exclusive != p.exclusive;
        p.exclusive = s.exclusive;
        g_player->ApplySettings();
        if (exclusiveChanged)
            g_player->Save();
        SettingsState now;
        ReadSettings(now);
        if (s.startWithWindows && !now.startWithWindows) {
            wchar_t exe[MAX_PATH];
            GetModuleFileNameW(nullptr, exe, MAX_PATH);
            std::wstring command = L"\"" + std::wstring(exe) + L"\"";
            RegSetKeyValueW(HKEY_CURRENT_USER, kRunKey, L"Midnight", REG_SZ, command.c_str(), (DWORD)(command.size() + 1) * sizeof(wchar_t));
        } else if (!s.startWithWindows && now.startWithWindows) {
            RegDeleteKeyValueW(HKEY_CURRENT_USER, kRunKey, L"Midnight");
        }
    }
} g_appSettings;

struct Core : IAIMPCore {
    ULONG WINAPI AddRef() override { return 1; }
    ULONG WINAPI Release() override { return 1; }
    HRESULT WINAPI QueryInterface(REFIID id, LPVOID* object) override
    {
        *object = nullptr;
        if (id == IID_IAIMPServiceMessageDispatcher)
            *object = static_cast<IAIMPServiceMessageDispatcher*>(&g_dispatcher);
        else if (id == IID_IAIMPServiceUI)
            *object = &g_interface;
        else if (id == IID_IAIMPServiceMenuManager)
            *object = &g_menus;
        else if (id == IID_IMidnightApp)
            *object = static_cast<IMidnightApp*>(&g_appSettings);
        else
            return g_player->QueryInterface(id, object);
        return S_OK;
    }
    HRESULT WINAPI CreateObject(REFIID id, void** object) override
    {
        *object = id == IID_IAIMPString       ? (void*)NewString(L"")
                  : id == IID_IAIMPObjectList ? (void*)NewObjectList()
                  : id == IID_IAIMPMenuItem   ? (void*)static_cast<IAIMPMenuItem*>(&g_menuItem)
                                              : nullptr;
        return *object ? S_OK : E_NOINTERFACE;
    }
    HRESULT WINAPI RegisterExtension(REFIID, IUnknown*) override { return S_OK; }
    HRESULT WINAPI UnregisterExtension(IUnknown*) override { return S_OK; }
    NOT_USED(HRESULT WINAPI GetPath(int, IAIMPString**))
    NOT_USED(HRESULT WINAPI RegisterService(IUnknown*))
} g_core;

}  // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR arguments, int)
{
    if (HWND running = FindWindowW(kWindowClass, nullptr)) {
        if (IsIconic(running))
            ShowWindow(running, SW_RESTORE);
        SetForegroundWindow(running);
        return 0;
    }
    OleInitialize(nullptr);
    SetCurrentProcessExplicitAppUserModelID(L"Midnight.Player");

    WNDCLASSEXW wc{sizeof wc};
    wc.style = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
    wc.lpfnWndProc = WindowProc;
    wc.hInstance = instance;
    wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
    wc.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(1));
    wc.lpszClassName = kWindowClass;
    RegisterClassExW(&wc);

    wchar_t exe[MAX_PATH];
    std::wstring folder(exe, GetModuleFileNameW(nullptr, exe, MAX_PATH));
    UseBundledTools(folder.substr(0, folder.find_last_of(L'\\')), RoamingFolder());

    SetEnvironmentVariableW(L"MIDNIGHT_DIR", DataDirectory().c_str());  // the engine started from here uses the same folder
    Player player(DataDirectory());
    g_player = &player;
    HWND hwnd = CreateWindowExW(0, kWindowClass, L"Midnight", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, 1180, 780,
                                nullptr, nullptr, instance, nullptr);
    if (!hwnd)
        return 1;
    g_window.handle = hwnd;
    BOOL dark = TRUE;
    COLORREF caption = RGB(8, 13, 31);  // Ink, the window's own ground colour
    DwmSetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof dark);
    DwmSetWindowAttribute(hwnd, DWMWA_CAPTION_COLOR, &caption, sizeof caption);

    player.hook = &g_dispatcher;
    if (!player.Open(hwnd, wcsstr(arguments, L"--silent") != nullptr))
        MessageBoxW(hwnd, L"Midnight could not open a sound output. Check that your speakers or headphones are on, then "
                          L"pick them in Midnight's device list.", L"Midnight", MB_ICONWARNING);
    media_controls::Open(hwnd, kMediaMessage);

    // Without this file nothing reads the songs: no covers, no mixes, and no error either
    if (GetFileAttributesW((DataDirectory() + L"\\engine_path.txt").c_str()) == INVALID_FILE_ATTRIBUTES)
        MessageBoxW(hwnd, L"Midnight can't read your songs from here, so covers and mixes will be missing.\n\nRun "
                          L"MidnightSetup.exe, or unzip the whole portable copy into a folder you can save to.", L"Midnight",
                    MB_ICONWARNING);

    IAIMPPlugin* midnight = nullptr;
    AIMPPluginGetHeader(&midnight);
    if (FAILED(midnight->Initialize(&g_core)) || !g_menuItem.open) {
        MessageBoxW(hwnd, L"Midnight could not start.", L"Midnight", MB_ICONERROR);
        return 1;
    }
    g_midnight = midnight;
    g_menuItem.open->OnExecute(nullptr);
    if (!IsWindowVisible(hwnd))  // Midnight is already open inside AIMP
        DestroyWindow(hwnd);

    MSG message;
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    Shutdown();
    media_controls::Close();
    player.Close();
    OleUninitialize();
    return 0;
}
