// midnight_visuals.dll: projectM (the open-source MilkDrop, LGPL 2.1) drawn into a plain picture, so Midnight can put it
// on its Visualizer page like anything else. It renders in a window that is never shown.
#define NOMINMAX
#include <GL/glew.h>
#include <windows.h>
#include <projectM-4/projectM.h>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <random>
#include <string>
#include <vector>

namespace {
constexpr double kPresetSeconds = 20.0;
constexpr double kLevelsPerSecond = 120.0;  // of 255: how fast a part of the picture may get brighter or darker
constexpr int kTiles = 8;

struct Visuals {
    HWND window = nullptr;
    HDC dc = nullptr;
    HGLRC gl = nullptr;
    projectm_handle pm = nullptr;
    std::vector<std::filesystem::path> presets;
    std::mt19937 random{(unsigned)GetTickCount64()};
    int width = 0, height = 0;
    bool next = true;  // load another preset before the next frame
    bool first = true;
    std::vector<unsigned char> shown;  // the picture last handed out
    std::chrono::steady_clock::time_point shownAt;
};

// Whatever context the caller had comes back when this goes out of scope
struct Current {
    HDC dc = wglGetCurrentDC();
    HGLRC gl = wglGetCurrentContext();
    explicit Current(const Visuals& v) { wglMakeCurrent(v.dc, v.gl); }
    ~Current() { wglMakeCurrent(dc, gl); }
};

// Nothing may flash (it can set off epilepsy), and there are too many presets to judge one by one: the average red,
// green and blue of every 64th of the picture moves slowly, and a faster change fades in instead.
void Calm(Visuals& v, unsigned char* now)
{
    const int width = v.width, height = v.height;
    const auto time = std::chrono::steady_clock::now();
    const double allowed = kLevelsPerSecond * std::min(1.0 / 30, std::chrono::duration<double>(time - v.shownAt).count());
    v.shownAt = time;
    long long moved[kTiles * kTiles][3]{}, count[kTiles * kTiles]{};
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x) {
            const size_t at = ((size_t)y * width + x) * 4;
            const int tile = y * kTiles / height * kTiles + x * kTiles / width;
            for (int c = 0; c < 3; ++c)
                moved[tile][c] += now[at + c] - v.shown[at + c];
            ++count[tile];
        }
    double most = 0;
    for (int t = 0; t < kTiles * kTiles; ++t)
        for (int c = 0; c < 3; ++c)
            most = std::max(most, (double)std::llabs(moved[t][c]) / std::max(1LL, count[t]));
    const int share = most <= allowed ? 256 : (int)(256 * allowed / most);  // of the way to the new picture
    for (size_t i = 0; i < v.shown.size(); ++i)
        v.shown[i] = (unsigned char)(v.shown[i] + (((now[i] - v.shown[i]) * share + 128) >> 8));
    std::copy(v.shown.begin(), v.shown.end(), now);
}

void LoadAnother(Visuals& v)
{
    v.next = false;
    if (v.presets.empty())
        return;  // projectM's own idle picture
    std::ifstream file(v.presets[v.random() % v.presets.size()], std::ios::binary);
    std::string text((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    if (!text.empty()) {
        projectm_load_preset_data(v.pm, text.c_str(), !v.first);  // nothing to blend from the first time
        v.first = false;
    }
}
}

extern "C" __declspec(dllexport) void mv_destroy(void* handle)
{
    Visuals* v = static_cast<Visuals*>(handle);
    if (!v)
        return;
    if (v->pm) {
        Current current(*v);
        projectm_destroy(v->pm);
    }
    if (v->gl)
        wglDeleteContext(v->gl);
    if (v->dc)
        ReleaseDC(v->window, v->dc);
    if (v->window)
        DestroyWindow(v->window);
    delete v;
}

// Null when this PC cannot do it (no OpenGL 3.3).
extern "C" __declspec(dllexport) void* mv_create(const wchar_t* presetFolder)
{
    Visuals* v = new Visuals;
    v->window = CreateWindowExW(WS_EX_TOOLWINDOW, L"STATIC", L"", WS_POPUP, 0, 0, 16, 16, nullptr, nullptr, nullptr, nullptr);
    v->dc = v->window ? GetDC(v->window) : nullptr;
    PIXELFORMATDESCRIPTOR format{sizeof(PIXELFORMATDESCRIPTOR), 1, PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER,
                                 PFD_TYPE_RGBA, 32};
    if (v->dc && SetPixelFormat(v->dc, ChoosePixelFormat(v->dc, &format), &format))
        v->gl = wglCreateContext(v->dc);
    if (v->gl) {
        Current current(*v);
        glewExperimental = GL_TRUE;
        if (glewInit() == GLEW_OK && GLEW_VERSION_3_3)
            v->pm = projectm_create();
        if (v->pm) {
            projectm_set_preset_duration(v->pm, kPresetSeconds);
            projectm_set_soft_cut_duration(v->pm, 3.0);
            projectm_set_fps(v->pm, 30);
            projectm_set_preset_switch_requested_event_callback(
                v->pm, [](bool, void* user) { static_cast<Visuals*>(user)->next = true; }, v);
            projectm_set_preset_switch_failed_event_callback(
                v->pm, [](const char*, const char*, void* user) { static_cast<Visuals*>(user)->next = true; }, v);
        }
    }
    if (!v->pm) {
        mv_destroy(v);
        return nullptr;
    }
    std::error_code error;
    if (presetFolder)
        for (std::filesystem::recursive_directory_iterator it(presetFolder, error), end; !error && it != end; it.increment(error))
            if (it->path().extension() == L".milk" && it->path().wstring().find(L"! Transition") == std::wstring::npos)
                v->presets.push_back(it->path());
    return v;
}

// One picture of width x height from the sound heard right now (interleaved stereo). The rows come bottom first,
// as a Windows bitmap wants them. Returns 0 when nothing was drawn.
extern "C" __declspec(dllexport) int mv_frame(void* handle, const float* stereo, int frames, int width, int height,
                                              unsigned int* pixels)
{
    Visuals* v = static_cast<Visuals*>(handle);
    if (!v || !pixels || width < 16 || height < 16 || width > 4096 || height > 4096)
        return 0;
    Current current(*v);
    if (width != v->width || height != v->height) {
        v->width = width;
        v->height = height;
        SetWindowPos(v->window, nullptr, 0, 0, width, height, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        projectm_set_window_size(v->pm, width, height);
        v->shown.assign((size_t)width * height * 4, 0);  // fades in from black
    }
    if (v->next)
        LoadAnother(*v);
    if (stereo && frames > 0)
        projectm_pcm_add_float(v->pm, stereo, std::min<unsigned>(frames, projectm_pcm_get_max_samples()), PROJECTM_STEREO);
    projectm_opengl_render_frame(v->pm);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glReadBuffer(GL_BACK);
    glPixelStorei(GL_PACK_ALIGNMENT, 4);
    glReadPixels(0, 0, width, height, GL_BGRA, GL_UNSIGNED_BYTE, pixels);
    Calm(*v, reinterpret_cast<unsigned char*>(pixels));
    return 1;
}
