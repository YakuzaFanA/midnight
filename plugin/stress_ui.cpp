// Tries to break the interface: a huge library with bad tags, then thousands of random clicks, keys, typing, wheel
// turns, drags and window sizes. It only passes when nothing crashes or hangs. Synthetic data only.
//   stress_ui.exe [seed] [steps]
#include <windows.h>
#include <gdiplus.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <string>

#include "ui_view.h"

static std::string Junk(std::mt19937& rng)
{
    static const char* pieces[] = {"", " ", "a", "Caf\xC3\xA9 \xC3\xB1", "\xE8\x8F\x8A\xE6\xB1\xA0", "\xF0\x9F\x8E\xB5", "\xFF\xFE", "\xC0\x80",
                                   "tab\there", "..\\..\\x", "%s%n", "<b>x</b>", "A very long title ", "\xE2\x80\xAE rtl"};
    std::string out;
    const int parts = rng() % 6;
    for (int i = 0; i < parts; ++i)
        out += pieces[rng() % (sizeof(pieces) / sizeof(*pieces))];
    if (rng() % 40 == 0)
        for (int i = 0; i < 3000; ++i)
            out += "W";  // a huge tag
    for (char& c : out)
        if (c == '\t' || c == '\n' || c == '\r')
            c = ' ';
    return out;
}

int main(int argc, char** argv)
{
    const unsigned seed = argc > 1 ? (unsigned)atoi(argv[1]) : 1;
    const int steps = argc > 2 ? atoi(argv[2]) : 20000;
    setvbuf(stdout, nullptr, _IONBF, 0);
    const bool trace = getenv("STRESS_TRACE") != nullptr;
    std::mt19937 rng(seed);
    ULONG_PTR token = 0;
    Gdiplus::GdiplusStartupInput input;
    Gdiplus::GdiplusStartup(&token, &input, nullptr);
    View::animations_enabled = (seed % 2) == 0;  // both the animated and the plain paths

    const char* kinds[] = {"repeat", "mood", "recent", "browse"};
    std::string text;
    const int lists = 12, perList = 2500;  // 30000 songs
    for (int l = 0; l < lists; ++l) {
        text += "P\t" + (l % 5 == 0 ? std::string() : Junk(rng) + "list" + std::to_string(l)) + "\t" + kinds[l % 4] + "\n";
        for (int t = 0; t < perList; ++t) {
            // the same path again and again (duplicates), odd bpm and length values
            const std::string path = "C:\\Music\\" + std::to_string(rng() % 20000) + (t % 7 == 0 ? Junk(rng) : "") + ".flac";
            text += "T\t" + path + "\t" + Junk(rng) + "\t" + Junk(rng) + "\t" + Junk(rng) + "\t" + std::to_string((int)(rng() % 400) - 100) +
                    "\t" + std::to_string((int)(rng() % 100000) - 50) + "\n";
        }
    }
    View* owned = new View;  // deleted before GDI+ shuts down, as the app does
    View& view = *owned;
    auto begin = std::chrono::steady_clock::now();
    ParseHome(text, view.library);
    size_t songs = 0;
    for (const auto& list : view.library.lists)
        songs += list.tracks.size();
    if (songs < 20000) {
        printf("only %zu songs parsed: the test would prove nothing\n", songs);
        return 2;
    }
    printf("parsed %zu lists, %zu songs in %lld ms\n", view.library.lists.size(), songs,
           (long long)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - begin).count());

    int width = 1100, height = 720;
    long long slowest = 0;
    HDC screen = GetDC(nullptr);
    for (int step = 0; step < steps; ++step) {
        const int x = (int)(rng() % (width + 40)) - 20, y = (int)(rng() % (height + 40)) - 20;
        Action action;
        const unsigned pick = rng() % 14;
        if (trace)
            printf("step %d action %u at %d,%d size %dx%d\n", step, pick, x, y, width, height);
        switch (pick) {
        case 0: case 1: case 2: view.Click(x, y, &action); break;
        case 3: view.DoubleClick(x, y, &action); break;
        case 4: view.RightClick(x, y); break;
        case 5: view.MouseMove(x, y, &action); break;
        case 6: view.MouseUp(x, y, &action); break;
        case 7: view.Wheel((int)(rng() % 2400) - 1200); break;
        case 8: case 9: view.KeyDown((WORD)(rng() % 256), &action); break;
        case 10: view.TypeLibraryChar((wchar_t)(rng() % 0x3000)); break;
        case 11: view.TypeRenameChar((wchar_t)(rng() % 0x3000), &action); break;
        case 12: view.Advance(); break;
        default: {
            // a random window size, from tiny to large
            static const int sizes[] = {1, 2, 50, 200, 500, 760, 900, 1100, 1600, 2560};
            width = sizes[rng() % 10];
            height = sizes[rng() % 10];
            break;
        }
        }
        if (step % 25 == 0) {
            HDC dc = CreateCompatibleDC(screen);
            HBITMAP bitmap = CreateCompatibleBitmap(screen, width, height);
            HGDIOBJ old = SelectObject(dc, bitmap);
            auto started = std::chrono::steady_clock::now();
            view.Paint(dc, width, height);
            slowest = (std::max)(slowest, (long long)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started).count());
            SelectObject(dc, old);
            DeleteObject(bitmap);
            DeleteDC(dc);
        }
    }
    ReleaseDC(nullptr, screen);
    printf("seed %u: %d random steps done, slowest paint %lld ms\n", seed, steps, slowest);
    delete owned;
    Gdiplus::GdiplusShutdown(token);
    return 0;
}
