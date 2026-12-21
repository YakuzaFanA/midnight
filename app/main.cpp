// Midnight as its own Windows app: the window and host services for the Midnight UI.
#include "bundle.h"
#include "data_dir.h"
#include "host_api.h"
#include "launch.h"
#include "media_controls.h"
#include "player.h"

#include <dwmapi.h>
#include <shellapi.h>
#include <shlobj.h>
#include <windowsx.h>

namespace {

const wchar_t kWindowClass[] = L"MidnightPlayer";
const UINT kMediaMessage = WM_APP + 3;
const UINT_PTR kTickTimer = Player::kTickTimer;

Player* g_player;

struct Window : midnight::WindowHost {
    HWND handle = nullptr;
    midnight::WindowEvents* events = nullptr;
    bool tracking = false;

    HWND Handle() const override { return handle; }
    void SetBounds(const RECT& r) override
    {
        SetWindowPos(handle, nullptr, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_NOZORDER | SWP_NOACTIVATE);
    }
    void Show() override
    {
        if (IsWindowVisible(handle))
            return;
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
    void Hide() override { ShowWindow(handle, SW_HIDE); }
    void Focus() override { ::SetFocus(handle); }
    void Invalidate() override { InvalidateRect(handle, nullptr, FALSE); }
} g_window;

// "Start with Windows" is the usual per-user Run entry
const wchar_t kRunKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";

struct Host : midnight::AppHost {
    std::function<void(midnight::PlayerEvent, int)> eventHandler;

    midnight::PlayerHost* Player() override { return g_player; }
    void SetEventHandler(std::function<void(midnight::PlayerEvent, int)> handler) override
    {
        eventHandler = std::move(handler);
    }
    midnight::WindowHost* AttachWindow(midnight::WindowEvents* events) override
    {
        g_window.events = events;
        return &g_window;
    }
    void DetachWindow() override { g_window.events = nullptr; }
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
        s.preamp = g_player->settings.preamp;
        s.eqHz = g_player->settings.eqHz;
        s.eqQ = g_player->settings.eqQ;
        s.eqType = g_player->settings.eqType;
        s.dither = g_player->settings.dither;
        s.eqCount = g_player->settings.eqCount;
        s.autoPreamp = g_player->settings.autoPreamp;
        s.startWithWindows = RegGetValueW(HKEY_CURRENT_USER, kRunKey, L"Midnight", RRF_RT_REG_SZ, nullptr, nullptr, nullptr) == ERROR_SUCCESS;
    }
    void ApplySettings(const SettingsState& s) override
    {
        PlayerSettings& p = g_player->settings;
        p.crossfadeSeconds = s.crossfadeSeconds;
        p.levelling = s.levelling;
        p.visualizerSync = s.visualizerSync;
        p.bands = s.bands;
        p.preamp = s.preamp;
        p.eqHz = s.eqHz;
        p.eqQ = s.eqQ;
        p.eqType = s.eqType;
        p.dither = s.dither;
        p.eqCount = s.eqCount;
        p.autoPreamp = s.autoPreamp;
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
    std::array<float, 32> Spectrum() override { return g_player->Spectrum(); }
    int Waveform(float* stereo, int frames) override { return g_player->Waveform(stereo, frames); }
    bool ReadTrackInfo(const std::wstring& path, TrackItem& track) override
    {
        bool ready;
        track = g_player->Info(path, &ready);
        return ready;
    }

    // From the player to Midnight, and on to Windows' media controls
    void DispatchEvent(midnight::PlayerEvent event, int param)
    {
        if (eventHandler)
            eventHandler(event, param);
        if (event == midnight::PlayerEvent::StreamStart || event == midnight::PlayerEvent::StreamStartSubtrack ||
            event == midnight::PlayerEvent::StateChanged || event == midnight::PlayerEvent::TrackInfoChanged) {
            PlaylistEntry* song = g_player->current();
            media_controls::Update(song ? g_player->Info(song->path) : TrackItem{}, (int)g_player->State());
        }
    }
} g_host;

bool g_started = false;

void Shutdown()
{
    if (!g_started)
        return;
    StopMidnight();
    g_started = false;
    g_player->onEvent = nullptr;
    g_player->Save();
}

LRESULT CALLBACK WindowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
{
    Window& w = g_window;
    int x = GET_X_LPARAM(lParam), y = GET_Y_LPARAM(lParam);
    unsigned modifiers = (GetKeyState(VK_CONTROL) < 0 ? midnight::kModCtrl : 0) | (GetKeyState(VK_SHIFT) < 0 ? midnight::kModShift : 0);
    switch (message) {
    case WM_PAINT: {
        PAINTSTRUCT paint;
        HDC dc = BeginPaint(hwnd, &paint);
        RECT area;
        GetClientRect(hwnd, &area);
        if (w.events)
            w.events->OnPaint(dc, area);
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
        if (w.events)
            w.events->OnMouseDown(message == WM_LBUTTONDOWN ? midnight::MouseButton::Left : midnight::MouseButton::Right, x, y, modifiers);
        return 0;
    case WM_LBUTTONDBLCLK:
        SetCapture(hwnd);
        if (w.events)
            w.events->OnMouseDoubleClick(midnight::MouseButton::Left, x, y, modifiers);
        return 0;
    case WM_LBUTTONUP:
        ReleaseCapture();
        if (w.events)
            w.events->OnMouseUp(midnight::MouseButton::Left, x, y, modifiers);
        return 0;
    case WM_MOUSEMOVE:
        if (!w.tracking) {
            TRACKMOUSEEVENT track{sizeof track, TME_LEAVE, hwnd};
            w.tracking = TrackMouseEvent(&track) != FALSE;
        }
        if (w.events)
            w.events->OnMouseMove(x, y, modifiers);
        return 0;
    case WM_MOUSELEAVE:
        w.tracking = false;
        if (w.events)
            w.events->OnMouseLeave();
        return 0;
    case WM_MOUSEWHEEL:
        if (w.events)
            w.events->OnMouseWheel(GET_WHEEL_DELTA_WPARAM(wParam), x, y, modifiers);
        return 0;
    case WM_KEYDOWN:
        if (w.events)
            w.events->OnKeyDown((uint16_t)wParam, modifiers);
        return 0;
    case WM_CHAR:
        if (w.events)
            w.events->OnKeyPress((wchar_t)wParam);
        return 0;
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
        else if ((wParam == media_controls::kPause) == (g_player->State() == midnight::PlayerState::Playing))
            g_player->TogglePlay();
        return 0;
    case WM_CLOSE:
        DestroyWindow(hwnd);
        return 0;
    case WM_ENDSESSION:
        if (wParam) {  // Windows ends the app right after this: close the normal way first
            DestroyWindow(hwnd);
            Shutdown();
            rust_engine::Finish(3000);  // Windows allows about five seconds
        }
        return 0;
    case WM_DESTROY: {
        WINDOWPLACEMENT place{sizeof place};
        GetWindowPlacement(hwnd, &place);
        const RECT& r = place.rcNormalPosition;
        wchar_t text[80];
        swprintf_s(text, L"%ld %ld %ld %ld %d", r.left, r.top, r.right, r.bottom, IsZoomed(hwnd) ? 1 : 0);
        g_player->window_place = text;
        if (w.events)
            w.events->OnDestroyed();
        w.events = nullptr;
        PostQuitMessage(0);
        return 0;
    }
    }
    return DefWindowProcW(hwnd, message, wParam, lParam);
}

}  // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR arguments, int)
{
    if (HWND running = FindWindowW(kWindowClass, nullptr)) {
        if (IsIconic(running))
            ShowWindow(running, SW_RESTORE);
        SetForegroundWindow(running);
        return 0;
    }
    wchar_t self[MAX_PATH];
    const std::wstring own(self, GetModuleFileNameW(nullptr, self, MAX_PATH));
    SetDllDirectoryW((own.substr(0, own.find_last_of(L'\\')) + L"\\bin").c_str());  // BASS is there; it is delay-loaded
    // by full path: an old copy left beside the exe (a portable folder unzipped over) must not be taken instead
    for (const wchar_t* name : {L"bass.dll", L"bassmix.dll", L"bassloud.dll", L"bassflac.dll", L"basswasapi.dll"})
        LoadLibraryW((own.substr(0, own.find_last_of(L'\\')) + L"\\bin\\" + name).c_str());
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

    player.onEvent = [](midnight::PlayerEvent event, int param) { g_host.DispatchEvent(event, param); };
    if (!player.Open(hwnd, wcsstr(arguments, L"--silent") != nullptr))
        MessageBoxW(hwnd, L"Midnight could not open a sound output. Check that your speakers or headphones are on, then "
                          L"pick them in Midnight's device list.", L"Midnight", MB_ICONWARNING);
    media_controls::Open(hwnd, kMediaMessage);

    // Without this file nothing reads the songs: no covers, no mixes, and no error either
    if (GetFileAttributesW((DataDirectory() + L"\\engine_path.txt").c_str()) == INVALID_FILE_ATTRIBUTES)
        MessageBoxW(hwnd, L"Midnight can't read your songs from here, so covers and mixes will be missing.\n\nRun "
                          L"MidnightSetup.exe, or unzip the whole portable copy into a folder you can save to.", L"Midnight",
                    MB_ICONWARNING);

    if (!StartMidnight(&g_host)) {
        MessageBoxW(hwnd, L"Midnight could not start.", L"Midnight", MB_ICONERROR);
        return 1;
    }
    g_started = true;
    OpenMidnight();
    if (!IsWindowVisible(hwnd))
        DestroyWindow(hwnd);

    MSG message;
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    Shutdown();
    media_controls::Close();
    player.Close();
    rust_engine::Finish(10000);  // silent by now
    OleUninitialize();
    return 0;
}
