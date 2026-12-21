// Renders the view to PNG files and checks navigation. Usage: test_ui <output folder>
#include "album_names.h"
#include "discord_presence.h"
#include "heard_time.h"
#include "launch.h"
#include "ui_text.h"
#include "ui_view.h"

// Optional host test links ui_host.cpp and player.cpp with test_player.cpp's fake audio.
#ifdef MIDNIGHT_TEST_HOST
#include "ui_host.h"
#include "../app/player.h"
#endif

#include <algorithm>
using std::max;
using std::min;

#include <gdiplus.h>
#include <shellapi.h>

#include <cmath>
#include <chrono>
#include <fstream>
#include <iterator>
#include <set>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <string>
#include <thread>

#include "ui_view.h"

static int failures = 0;
#define CHECK(condition)                                                     \
    do {                                                                     \
        if (!(condition)) {                                                  \
            printf("FAIL line %d: %s\n", __LINE__, #condition);              \
            ++failures;                                                      \
        }                                                                    \
    } while (0)

static const char* kHome =
    "P\tOn Repeat\trepeat\n"
    "T\tC:\\Music\\a.flac\tSexy Eyes\tDr. Hook\tClassic Rock\t104\t180\n"
    "T\tC:\\Music\\b.flac\tSeven Goblins\tMasayoshi Takanaka\tJazz;Jazz Fusion\t137\t192\n"
    "T\tC:\\Music\\c.flac\tHoliday\tKingo Hamada\t\t138\t268\n"
    "P\tCalm Mix\tmood\n"
    "T\tC:\\Music\\b.flac\tSeven Goblins\tMasayoshi Takanaka\tJazz\t137\t192\n"
    "T\tC:\\Music\\d.flac\tSlow Rain\tMira Vale\tambient\t70\t200\n"
    "P\tRecently played\trecent\n"
    "T\tC:\\Music\\e.flac\t\xE8\x8F\x8A\xE6\xB1\xA0\xE3\x81\xB2\xE3\x81\xBF\xE3\x81\x93\t\xE6\x9D\xB1\xE5\x8C\x97\xE6\x96\xB0\xE5\xB9\xB9\xE7\xB7\x9A\tJazz\t93\t337\n"
    "T\tC:\\Music\\a.flac\tSexy Eyes\tDr. Hook\tClassic Rock\t104\t180\n"
    "P\tCalm Mix\tbrowse\n"
    "T\tC:\\Music\\d.flac\tSlow Rain\tMira Vale\tambient\t70\t200\n"
    "P\tEnergetic Mix\tbrowse\n"
    "T\tC:\\Music\\a.flac\tSexy Eyes\tDr. Hook\tClassic Rock\t104\t180\n";

static const int W = 1100, H = 720;

static bool SavePng(HBITMAP bitmap, const std::wstring& path)
{
    Gdiplus::Bitmap image(bitmap, nullptr);
    CLSID png;
    UINT count = 0, size = 0;
    Gdiplus::GetImageEncodersSize(&count, &size);
    std::string buffer(size, '\0');
    auto* encoders = reinterpret_cast<Gdiplus::ImageCodecInfo*>(&buffer[0]);
    Gdiplus::GetImageEncoders(count, size, encoders);
    for (UINT i = 0; i < count; ++i)
        if (wcscmp(encoders[i].MimeType, L"image/png") == 0)
            png = encoders[i].Clsid;
    return image.Save(path.c_str(), &png, nullptr) == Gdiplus::Ok;
}

static bool SaveSolidJpg(const std::wstring& path, Rgb topLeft, Rgb bottomRight, int size = 64)
{
    Gdiplus::Bitmap bmp(size, size, PixelFormat24bppRGB);
    Gdiplus::Graphics g(&bmp);
    Gdiplus::LinearGradientBrush grad(
        Gdiplus::PointF(0.0f, 0.0f), Gdiplus::PointF((Gdiplus::REAL)size, (Gdiplus::REAL)size),
        Gdiplus::Color(255, (BYTE)topLeft.r, (BYTE)topLeft.g, (BYTE)topLeft.b),
        Gdiplus::Color(255, (BYTE)bottomRight.r, (BYTE)bottomRight.g, (BYTE)bottomRight.b));
    g.FillRectangle(&grad, 0, 0, size, size);
    CLSID jpg{};
    UINT count = 0, bytes = 0;
    Gdiplus::GetImageEncodersSize(&count, &bytes);
    std::string buffer(bytes, '\0');
    auto* encoders = reinterpret_cast<Gdiplus::ImageCodecInfo*>(&buffer[0]);
    Gdiplus::GetImageEncoders(count, bytes, encoders);
    bool found = false;
    for (UINT i = 0; i < count; ++i) {
        if (wcscmp(encoders[i].MimeType, L"image/jpeg") == 0) {
            jpg = encoders[i].Clsid;
            found = true;
            break;
        }
    }
    return found && bmp.Save(path.c_str(), &jpg, nullptr) == Gdiplus::Ok;
}

static void Render(View& view, const std::wstring& path, int width = W, int height = H)
{
    HDC screen = GetDC(nullptr);
    HDC dc = CreateCompatibleDC(screen);
    BITMAPINFO info{};
    info.bmiHeader = {sizeof(BITMAPINFOHEADER), width, -height, 1, 32, BI_RGB};
    void* bits = nullptr;
    HBITMAP bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    HGDIOBJ old = SelectObject(dc, bitmap);
    view.Paint(dc, width, height);
    SelectObject(dc, old);
    CHECK(SavePng(bitmap, path));
    DeleteObject(bitmap);
    DeleteDC(dc);
    ReleaseDC(nullptr, screen);
}

static std::vector<uint32_t> RenderPixels(View& view, int width = W, int height = H)
{
    std::vector<uint32_t> pixels((size_t)width * (size_t)height, 0);
    HDC screen = GetDC(nullptr);
    HDC dc = CreateCompatibleDC(screen);
    BITMAPINFO info{};
    info.bmiHeader = {sizeof(BITMAPINFOHEADER), width, -height, 1, 32, BI_RGB};
    void* bits = nullptr;
    HBITMAP bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    HGDIOBJ old = SelectObject(dc, bitmap);
    view.Paint(dc, width, height);
    if (bits)
        memcpy(pixels.data(), bits, pixels.size() * sizeof(uint32_t));
    SelectObject(dc, old);
    DeleteObject(bitmap);
    DeleteDC(dc);
    ReleaseDC(nullptr, screen);
    return pixels;
}

// Finds the first spot that, when clicked, produces a result matching want.
static bool Find(View& view, int* fx, int* fy, bool (*match)(View&, int, int))
{
    for (int y = 20; y < H; y += 6)
        for (int x = 20; x < W; x += 6)
            if (match(view, x, y)) {
                *fx = x;
                *fy = y;
                return true;
            }
    return false;
}

#ifdef MIDNIGHT_TEST_HOST
static void CheckDjQueue(const std::wstring& folder)
{
    struct Host : midnight::AppHost {
        explicit Host(const std::wstring& dir) : player(dir) {}
        ::Player player;
        midnight::PlayerHost* Player() override { return &player; }
        void SetEventHandler(std::function<void(midnight::PlayerEvent, int)>) override {}
        midnight::WindowHost* AttachWindow(midnight::WindowEvents*) override { return nullptr; }
        void DetachWindow() override {}
        void ReadSettings(SettingsState&) override {}
        void ApplySettings(const SettingsState&) override {}
        std::array<float, 32> Spectrum() override { return {}; }
        int Waveform(float*, int) override { return 0; }
        bool ReadTrackInfo(const std::wstring&, TrackItem&) override { return false; }
    } host(folder);
    HomeWindow window;
    if (!AtomicWriteBytes(folder + L"\\no_discord", "")) {
        CHECK(false);
        return;
    }
    CHECK(window.Install(&host, folder));
    auto* list = host.player.CreatePlaylist(L"DJ");
    auto current = list->Add(L"current.flac");
    list->Add(L"playlist-next.flac");
    auto first = list->Add(L"queued-first.flac");
    auto second = list->Add(L"queued-second.flac");
    CHECK(host.player.PlayItem(current));
    CHECK(window.ResolveNextSongPath(current->Path()) == L"playlist-next.flac");
    CHECK(host.player.Queue().Add(first));
    CHECK(host.player.Queue().Add(second));
    CHECK(window.ResolveNextSongPath(current->Path()) == first->Path());
    CHECK(host.player.Queue().MoveAt(1, 0));
    CHECK(window.ResolveNextSongPath(current->Path()) == second->Path());
    host.player.Next();
    CHECK(host.player.CurrentItem() == second);
    CHECK(window.ResolveNextSongPath(second->Path()) == first->Path());
    window.Uninstall();
}
#endif

struct PlayLineWriter {
    std::string bytes;
    DWORD firstWrite;
    BOOL firstResult;
    int calls = 0;

    static BOOL WINAPI Write(HANDLE file, LPCVOID data, DWORD size, LPDWORD written, LPOVERLAPPED)
    {
        auto& writer = *static_cast<PlayLineWriter*>(file);
        bool first = writer.calls++ == 0;
        *written = first ? (std::min)(size, writer.firstWrite) : size;
        writer.bytes.append(static_cast<const char*>(data), *written);
        return first ? writer.firstResult : TRUE;
    }
};

static void CheckPagePaints(const std::wstring& folder, bool timing)
{
    View view;
    Library library{{{L"Your songs", L"library", {}}, {L"Playing", L"user", {}},
                     {L"Viewing", L"user", {}}}};
    std::vector<std::wstring> likes;
    const int size = timing ? 6000 : 60;
    for (int i = 0; i < size; ++i) {
        TrackItem song = TrackFromPath(L"C:\\Music\\song" + std::to_wstring(i) + L".mp3");
        song.artist = i < 24 ? L"Band" : L"Artist " + std::to_wstring(i % 250);
        song.album = i < 24 ? L"Album" : L"Album " + std::to_wstring(i / 12);
        song.genre = L"Rock";
        song.bpm = 100;
        if (i % (size / 60) == 0)
            likes.push_back(song.path);
        if (i < 6)
            library.lists[i < 3 ? 1 : 2].tracks.push_back(song);
        library.lists[0].tracks.push_back(std::move(song));
    }
    view.SetLibrary(library);
    view.SetLikes(likes);
    const std::wstring home = folder + L"\\paint_home.tsv";
    CHECK(AtomicWriteBytes(home, ""));
    int tagReads = 0;
    view.readAlbumTags = [&](TrackItem&) {
        ++tagReads;
        WIN32_FILE_ATTRIBUTE_DATA attributes{};
        return GetFileAttributesExW(home.c_str(), GetFileExInfoStandard, &attributes) != FALSE;
    };
    auto paint = [&](const char* name) {
        const auto first = RenderPixels(view);
        const int frames = timing ? 200 : 4;
        HDC dc = CreateCompatibleDC(nullptr);
        BITMAPINFO info{};
        info.bmiHeader = {sizeof(BITMAPINFOHEADER), W, -H, 1, 32, BI_RGB};
        void* bits = nullptr;
        HBITMAP bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
        HGDIOBJ old = SelectObject(dc, bitmap);
        const auto start = std::chrono::steady_clock::now();
        for (int i = 0; i < frames; ++i)
            view.Paint(dc, W, H);
        const auto elapsed = std::chrono::steady_clock::now() - start;
        GdiFlush();
        CHECK(bits && std::memcmp(bits, first.data(), first.size() * sizeof(first[0])) == 0);
        if (timing) {
            uint32_t hash = 2166136261u;
            for (uint32_t pixel : first)
                hash = (hash ^ pixel) * 16777619u;
            printf("%s: %.3f ms/paint (%d paints), pixels %08x\n", name,
                   std::chrono::duration<double, std::milli>(elapsed).count() / frames, frames, hash);
        }
        SelectObject(dc, old);
        DeleteObject(bitmap);
        DeleteDC(dc);
    };
    view.OpenAlbumPage(L"Album", L"Band");
    paint("Album");
    CHECK(tagReads == 24);
    CHECK(view.playlist_builds().album == 1);
    view.OpenArtistPage(L"Band");
    paint("Artist");
    CHECK(view.playlist_builds().artist == 1);
    auto liked = view.library_liked_rect();
    Action action;
    view.Click((liked.left + liked.right) / 2, (liked.top + liked.bottom) / 2, &action);
    CHECK(view.page() == View::Page::Liked);
    paint("Liked");
    CHECK(view.playlist_builds().liked == 1);
    NowPlaying now;
    now.shuffleMode = ShuffleMode::Smart;
    view.SetNowPlaying(now);
    view.OpenPlaylistPage(2);
    view.SetPlayingListIndex(1);
    paint("Smart Shuffle (other playlist)");
    CHECK(view.playlist_builds().smartPreview == 1);
    if (timing)
        return;

    view.OpenAlbumPage(L"Album", L"Artist 24");
    PlaylistItem page;
    CHECK(view.ResolvePlaylist(View::kAlbumList, &page) && page.tracks.empty());
    view.OpenAlbumPage(L"Album");
    paint("Album with another filter");
    CHECK(view.playlist_builds().album == 3 && tagReads == 24);

    view.OpenPlaylistPage(2);
    view.SetPlayingListIndex(1);
    const auto smartBefore = RenderPixels(view);
    TrackItem added = TrackFromPath(L"C:\\Music\\Added.mp3");
    added.album = L"Album";
    added.artist = L"Band";
    CHECK(view.AddTracksToPlaylist(2, {added}) == 1);
    CHECK(RenderPixels(view) != smartBefore);
    CHECK(view.playlist_builds().smartPreview == 2);
    view.OpenAlbumPage(L"Album", L"Band");
    paint("Album after playlist edit");
    CHECK(view.ResolvePlaylist(View::kAlbumList, &page) && page.tracks.size() == 25);
    CHECK(page.tracks.back().path == added.path);
    CHECK(view.playlist_builds().album == 4 && tagReads == 49);

    view.OpenArtistPage(L"Band");
    paint("Artist after playlist edit");
    CHECK(view.ResolvePlaylist(View::kArtistList, &page) && page.tracks.size() == 25);
    CHECK(view.playlist_builds().artist == 2);
    const auto artistBefore = RenderPixels(view);
    view.SetArtistMerges({{L"artist 24", L"band"}});
    CHECK(RenderPixels(view) != artistBefore);
    CHECK(view.ResolvePlaylist(View::kArtistList, &page) && page.tracks.size() == 26);
    CHECK(view.playlist_builds().artist == 3);
    library.lists[0].tracks[0].title = L"Reloaded title";
    view.SetLibrary(std::move(library));
    paint("Artist after reload");
    CHECK(view.ResolvePlaylist(View::kArtistList, &page) && page.tracks.size() == 25);
    CHECK(page.tracks.front().title == L"Reloaded title");
    CHECK(view.playlist_builds().artist == 4);
    view.OpenAlbumPage(L"Album", L"Band");
    paint("Album after reload");
    CHECK(view.ResolvePlaylist(View::kAlbumList, &page) && page.tracks.size() == 24);
    CHECK(page.tracks.front().title == L"Reloaded title");
    CHECK(view.playlist_builds().album == 5 && tagReads == 73);

    now.path = likes.front();
    now.title = L"Reloaded title";
    now.state = 1;
    view.SetNowPlaying(now);
    liked = view.library_liked_rect();
    view.Click((liked.left + liked.right) / 2, (liked.top + liked.bottom) / 2, &action);
    const auto likedBefore = RenderPixels(view);
    CHECK(view.ResolvePlaylist(View::kLikedList, &page) && page.tracks.front().title == L"Reloaded title");
    RECT heart = view.heart_btn_rect();
    view.Click((heart.left + heart.right) / 2, (heart.top + heart.bottom) / 2, &action);
    CHECK(action.type == Action::UnlikeTrack);
    CHECK(RenderPixels(view) != likedBefore);
    CHECK(view.ResolvePlaylist(View::kLikedList, &page) && page.tracks.size() == likes.size() - 1);
    CHECK(view.playlist_builds().liked == 3);
}

int main(int argc, char** argv)
{
    std::wstring folder = argc > 1 ? std::wstring(argv[1], argv[1] + strlen(argv[1])) : L".";
    GdiplusScope gdiplus;
    View::animations_enabled = false;  // the layout and click tests below expect screens to change at once; animations have their own tests at the end
    if (argc > 2 && std::string(argv[2]) == "--paint-timing") {
        CheckPagePaints(folder, true);
        return failures != 0;
    }
    CheckPagePaints(folder, false);

#ifdef MIDNIGHT_TEST_HOST
    CheckDjQueue(folder);
#endif

    {
        const std::wstring app = folder + L"\\Midnight test app";
        const std::wstring pythonDir = app + L"\\python";
        const std::wstring python = pythonDir + L"\\python.exe";
        const auto clean = [&] {
            DeleteFileW(python.c_str());
            RemoveDirectoryW(pythonDir.c_str());
            RemoveDirectoryW(app.c_str());
        };
        clean();  // a leftover from an earlier run in the same folder
        CHECK(CreateDirectoryW(app.c_str(), nullptr));
        CHECK(PythonCommand(L"-B stats.py --tsv", app) == L"python -B stats.py --tsv");
        CHECK(CreateDirectoryW(pythonDir.c_str(), nullptr));
        HANDLE file = CreateFileW(python.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        CHECK(file != INVALID_HANDLE_VALUE);
        if (file != INVALID_HANDLE_VALUE)
            CloseHandle(file);
        CHECK(PythonCommand(L"-B stats.py --tsv", app) == L"\"" + python + L"\" -B stats.py --tsv");
        clean();
    }

    {
        // Half-second ticks see a 20 s song last at 19.6 s: played to its end, all 20 s count
        HeardTime heard;
        heard.Reset(0);
        for (int i = 1; i <= 39; ++i)
            heard.Tick(i * 0.5 + 0.1);
        CHECK(heard.seconds() < 20.0);
        heard.ReachedEnd(20.0);
        CHECK(std::abs(heard.seconds() - 20.0) < 1e-9);
        heard.ReachedEnd(20.0);
        CHECK(std::abs(heard.seconds() - 20.0) < 1e-9);
        HeardTime skipped;  // stopped 5 s before the end: nothing added
        skipped.Reset(0);
        skipped.Tick(1.0);
        skipped.ReachedEnd(6.0);
        CHECK(skipped.seconds() == 1.0);
    }

    {
        HeardTime heard;
        heard.Reset(0);
        for (int i = 1; i <= 10; ++i)
            heard.Tick(i);
        CHECK(heard.seconds() == 10);
        heard.Seek(230);
        CHECK(heard.seconds() == 10);
        heard.Tick(231);
        CHECK(heard.seconds() == 11);
        heard.Seek(5);
        CHECK(heard.seconds() == 11);
        heard.Tick(6);
        CHECK(heard.seconds() == 12);
        Sleep(50);  // paused, no position ticks
        CHECK(heard.seconds() == 12);
        heard.Tick(7);
        CHECK(heard.seconds() == 13);
        heard.Tick(37);
        CHECK(heard.seconds() == 13);
        heard.Tick(38);
        CHECK(heard.seconds() == 14);
        heard.Reset(90);
        CHECK(heard.seconds() == 0);
        heard.Tick(91);
        CHECK(heard.seconds() == 1);
    }

    {
        PlayLineWriter full{{}, 3, TRUE};
        CHECK(AppendPlayLine(&full, "{}\n", PlayLineWriter::Write));
        CHECK(full.bytes == "{}\n" && full.calls == 1);

        PlayLineWriter partial{{}, 1, TRUE};
        CHECK(!AppendPlayLine(&partial, "{}\n", PlayLineWriter::Write));
        CHECK(partial.bytes == "{\n" && partial.calls == 2);

        PlayLineWriter failed{{}, 0, FALSE};
        CHECK(!AppendPlayLine(&failed, "{}\n", PlayLineWriter::Write));
        CHECK(failed.bytes == "\n" && failed.calls == 2);
    }

    {
        // A settings flag that cannot be written says so, so the switch can show what the engine will really do
        const std::wstring flag = folder + L"\\flag-test";
        CHECK(SetFlagFile(flag, true) && (GetFileAttributesW(flag.c_str()) != INVALID_FILE_ATTRIBUTES));
        CHECK(SetFlagFile(flag, false) && !(GetFileAttributesW(flag.c_str()) != INVALID_FILE_ATTRIBUTES));
        CHECK(SetFlagFile(flag, false));
        CHECK(!SetFlagFile(folder + L"\\missing-folder\\no_online", true));
    }
    {
        // A play's seconds reach scrobble.py with their fraction: 90.8 of 181 s is past half, 90 is not
        CHECK(SecondsText(90.8) == L"90.800");
        CHECK(SecondsText(30.0) == L"30.000");
        CHECK(SecondsText(0.0405) == L"0.041");
        CHECK(SecondsText(-1.0) == L"0.000");
    }

    {
        const std::wstring path = folder + L"\\atomic-write.txt";
        auto read = [&] {
            std::ifstream in(path, std::ios::binary);
            return std::string(std::istreambuf_iterator<char>(in), {});
        };
        auto open = [&] {
            return CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                               nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        };
        CHECK(AtomicWriteBytes(path, "old"));
        HANDLE reader = open();
        CHECK(reader != INVALID_HANDLE_VALUE);
        if (reader != INVALID_HANDLE_VALUE) {
            std::thread release([reader] {
                Sleep(200);
                CloseHandle(reader);
            });
            CHECK(AtomicWriteBytes(path, "new"));
            release.join();
            CHECK(read() == "new");
        }

        CHECK(AtomicWriteBytes(path, "kept"));
        reader = open();
        CHECK(reader != INVALID_HANDLE_VALUE);
        if (reader != INVALID_HANDLE_VALUE) {
            CHECK(!AtomicWriteBytes(path, "blocked"));
            CloseHandle(reader);
            CHECK(read() == "kept");
        }
    }

    CHECK(AlbumKey(L"Midnight Cruisin'") == L"midnight cruisin'");
    CHECK(AlbumKey(L"midnight cruisin' (2020 Remastered)") == L"midnight cruisin'");
    CHECK(AlbumKey(L"MIDNIGHT CRUISIN' [Deluxe Edition]") == L"midnight cruisin'");
    CHECK(AlbumKey(L"First Light (+1) [2018 Remaster] (+1; 2018 Remaster)") == AlbumKey(L"First Light (+1)"));
    CHECK(AlbumKey(L"Mugshot (Live)") != AlbumKey(L"Mugshot"));
    CHECK(AlbumKey(L"1999") == L"1999");
    CHECK(AlbumKey(L"").empty());
    CHECK(AlbumKey(L"\u3000\uff26irst\u00a0\tLight\uff08MONO\uff09 [2019]") == L"first light");
    CHECK(AlbumKey(L"Album (Expanded) [Anniversary] (Bonus) [Stereo]") == L"album");
    CHECK(AlbumKey(L"Album (x2020) [2020x]") == L"album (x2020) [2020x]");
    CHECK(AlbumKey(L"\u0130 (ED\u0130TION)") == L"i\u0307");

    CHECK(NormArtistKey(L"Kingo Hamada (\u6ff1\u7530\u91d1\u543e)") == L"kingo hamada");
    CHECK(NormArtistKey(L"Daft Punk;Pharrell Williams;Nile Rodgers") == L"daft punk");
    CHECK(NormArtistKey(L"TOTO") == L"toto");
    CHECK(NormArtistKey(L"Anri [live]") == L"anri");
    CHECK(NormArtistKey(L"(Unknown)") == L"(unknown)");
    CHECK(NormArtistKey(L"\t (Unknown  Artist) ; Guest") == L"(unknown  artist)");
    CHECK(NormArtistKey(L"  Daft [live]Punk\u00a0 (2020) ") == L"daft punk");
    CHECK(NormArtistKey(L"  ; Guest").empty());

    {
        View view;
        std::vector<TrackItem> tracks;
        for (const wchar_t* title : {L"2-1", L"untagged A", L"1-2 A", L"1-1", L"1-2 B", L"untagged B"}) {
            TrackItem track = TrackFromPath(std::wstring(L"C:\\AlbumTest\\") + title + L".mp3");
            track.title = title;
            track.album = L"Album";
            tracks.push_back(std::move(track));
        }
        view.SetLibrary({{{L"Playlist", L"user", tracks}}});
        const std::vector<unsigned> numbers{1, 0, 2, 1, 2, 0};
        bool ready = false;
        view.readAlbumTags = [&](TrackItem& track) {
            if (!ready)
                return false;
            for (size_t i = 0; i < tracks.size(); ++i) {
                if (track.path == tracks[i].path) {
                    track.trackNumber = numbers[i];
                    track.discNumber = i == 0 || i == 1 ? 2 : (i == 3 ? 0 : 1);
                    return true;
                }
            }
            return false;
        };
        view.OpenAlbumPage(L"Album");
        RenderPixels(view, 1024, 768);
        const RECT play = view.playlist_play_rect();
        Action action;
        view.Click((play.left + play.right) / 2, (play.top + play.bottom) / 2, &action);
        CHECK(action.type == Action::PlayList && action.list == View::kAlbumList && action.track == 0);
        PlaylistItem album;
        CHECK(view.ResolvePlaylist(action.list, &album) == &album);
        CHECK(album.albumTagsPending);
        int rowX = 0, rowY = 0;
        CHECK(Find(view, &rowX, &rowY, [](View& v, int x, int y) {
            Action hit;
            return v.DoubleClick(x, y, &hit) && hit.type == Action::PlayTrack &&
                   hit.list == View::kAlbumList && hit.track == 0;
        }));
        ready = true;
        view.RefreshAlbumTags();
        RenderPixels(view, 1024, 768);
        CHECK(view.ResolvePlaylist(action.list, &album) == &album);
        CHECK(!album.albumTagsPending);
        Action select;
        view.KeyDown(VK_RETURN, &select);
        CHECK(select.type == Action::PlayTrack && select.path == tracks.front().path);
        view.DoubleClick(rowX, rowY, &select);
        CHECK(select.type == Action::PlayTrack && select.path == tracks[3].path);
        const std::vector<size_t> expected{3, 2, 4, 0, 1, 5};
        CHECK(album.tracks.size() == expected.size());
        const PlaylistItem* playlist = view.ResolvePlaylist(0, nullptr);
        CHECK(playlist && playlist->tracks.size() == tracks.size());
        for (size_t i = 0; i < expected.size(); ++i) {
            CHECK(album.tracks[i].path == tracks[expected[i]].path);
            CHECK(playlist->tracks[i].path == tracks[i].path);
        }
    }

    {
        View view;
        auto song = [](const wchar_t* path, const wchar_t* title, const wchar_t* album,
                       unsigned disc, unsigned number, const wchar_t* artist = L"Band") {
            TrackItem track = TrackFromPath(path);
            track.title = title;
            track.album = album;
            track.artist = artist;
            track.discNumber = disc;
            track.trackNumber = number;
            return track;
        };
        const std::vector<TrackItem> tracks{
            song(L"C:\\Remaster\\two.mp3", L"Two", L"Album (2020 Remaster)", 1, 2),
            song(L"C:\\Original\\one.mp3", L"One", L"Album", 1, 1),
            song(L"C:\\Original\\two.mp3", L"  TWO  ", L"Album", 1, 2),
            song(L"C:\\Deluxe\\one.mp3", L"One", L"Album (Deluxe Edition)", 0, 1),
            song(L"C:\\Deluxe\\bonus.mp3", L"Two (Bonus)", L"Album (Deluxe Edition)", 1, 2),
            song(L"C:\\Deluxe\\disc2.mp3", L"One", L"Album (Deluxe Edition)", 2, 1),
            song(L"C:\\Original\\untagged.mp3", L"Two", L"Album", 1, 0),
            song(L"C:\\Remaster\\untagged.mp3", L"Two", L"Album (2020 Remaster)", 1, 0),
            song(L"C:\\Live\\one.mp3", L"One", L"Album (Live)", 1, 1),
            song(L"C:\\Other\\one.mp3", L"One", L"Album (Deluxe Edition)", 1, 1, L"Other Band"),
        };
        view.SetLibrary({{{L"Your songs", L"library", tracks}}});
        RenderPixels(view);
        auto click = [&](RECT rect, Action& action) {
            return view.Click((rect.left + rect.right) / 2, (rect.top + rect.bottom) / 2, &action);
        };
        Action action;
        CHECK(click(view.library_chip_rects()[1], action));
        RenderPixels(view);
        const auto rows = view.library_row_rects();
        CHECK(rows.size() == 2);
        if (!rows.empty()) {
            CHECK(click(rows.front(), action));
            CHECK(view.page() == View::Page::Album && view.current_album() == L"Album");
        }

        RenderPixels(view);
        CHECK(click(view.library_search_btn_rect(), action));
        for (wchar_t ch : std::wstring(L"2020 Remaster"))
            CHECK(view.TypeLibraryChar(ch));
        RenderPixels(view);
        CHECK(view.library_row_rects().size() == 1);
        if (!view.library_row_rects().empty()) {
            CHECK(click(view.library_row_rects().front(), action));
            CHECK(view.current_album() == L"Album");
        }

        view.OpenAlbumPage(L"Album (2020 Remaster)");
        RenderPixels(view);
        click(view.playlist_play_rect(), action);
        CHECK(action.type == Action::PlayList && action.list == View::kAlbumList && action.track == 0);
        PlaylistItem album;
        CHECK(view.ResolvePlaylist(action.list, &album) == &album);
        CHECK(album.name == L"Album");
        std::vector<std::wstring> paths;
        for (const auto& track : album.tracks)
            paths.push_back(track.path);
        CHECK((paths == std::vector<std::wstring>{tracks[1].path, tracks[0].path, tracks[4].path,
                                                 tracks[5].path, tracks[6].path, tracks[7].path}));

        view.OpenAlbumPage(L"Album", L"Other Band");
        CHECK(view.ResolvePlaylist(View::kAlbumList, &album) == &album);
        CHECK(album.tracks.size() == 1 && album.tracks.front().path == tracks[9].path);
    }

    {
        View view;
        Library library;
        CHECK(ParseHome("P\tYour songs\tlibrary\n"
                        "T\tone.mp3\tOne\tSome Artist [Note];Guest Artist\t\t0\t0\t\tSame Album\n"
                        "T\ttwo.mp3\tTwo\tSome Artist\t\t0\t0\t\tSame Album\n"
                        "T\tthree.mp3\tThree\t\xe3\x83\x9f\xe3\x83\xa9\t\t0\t0\tcover.jpg\tSame Album\n"
                        "T\tfour.mp3\tFour\tOther Band\t\t0\t0\t\tSame Album\n", library));
        view.SetLibrary(std::move(library));
        auto click = [&](RECT rect) {
            Action action;
            return view.Click((rect.left + rect.right) / 2, (rect.top + rect.bottom) / 2, &action);
        };
        RenderPixels(view);
        CHECK(click(view.library_chip_rects()[2]));
        RenderPixels(view);
        CHECK(view.library_row_rects().size() == 3);
        const std::wstring aboutPath = folder + L"\\artists.tsv";
        CHECK(AtomicWriteBytes(aboutPath, "Some Artist\tGroup \xe2\x80\xa2 France\tA band that plays songs.\tDiscogs\nbad line\n"));
        view.SetArtistInfoPath(aboutPath);
        CHECK(view.AboutArtist(L"Some Artist") && view.AboutArtist(L"Some Artist")->intro == L"A band that plays songs.");
        CHECK(!view.AboutArtist(L"Nobody"));
        view.OpenArtistPage(L"Some Artist");
        Render(view, folder + L"\\artist_about.png");
        view.OpenArtistPage(L"Some Artist [Note]");
        PlaylistItem artist;
        CHECK(view.ResolvePlaylist(View::kArtistList, &artist) == &artist);
        CHECK(artist.name == L"Some Artist");
        CHECK(artist.tracks.size() == 2);

        const std::wstring mergePath = folder + L"\\artist_merge.tsv";
        view.SetArtistMerges(LoadArtistMerges(mergePath));
        RenderPixels(view);
        CHECK(view.library_row_rects().size() == 3);
        CHECK(AtomicWriteBytes(mergePath, "\xef\xbb\xbf\xe3\x83\x9f\xe3\x83\xa9\tsome artist\r\n"
                                          "other band\tsome artist\textra\nother band\t\nmissing tab\n"));
        view.SetArtistMerges(LoadArtistMerges(mergePath));
        RenderPixels(view);
        CHECK(view.library_row_rects().size() == 2);
        view.OpenArtistPage(L"\u30df\u30e9");
        CHECK(view.ResolvePlaylist(View::kArtistList, &artist) == &artist);
        CHECK(artist.name == L"\u30df\u30e9" && artist.cover == L"cover.jpg");
        std::vector<std::wstring> paths;
        for (const auto& track : artist.tracks)
            paths.push_back(track.path);
        CHECK((paths == std::vector<std::wstring>{L"one.mp3", L"two.mp3", L"three.mp3"}));

        view.OpenArtistPage(L"Other Band");
        CHECK(view.ResolvePlaylist(View::kArtistList, &artist) == &artist);
        CHECK(artist.tracks.size() == 1 && artist.tracks.front().path == L"four.mp3");
        view.OpenAlbumPage(L"Same Album", L"Some Artist [Note]");
        PlaylistItem album;
        CHECK(view.ResolvePlaylist(View::kAlbumList, &album) == &album);
        CHECK(album.tracks.size() == 3 && album.tracks.back().path == L"three.mp3");

        RenderPixels(view);
        CHECK(click(view.library_search_btn_rect()));
        for (wchar_t ch : std::wstring(L"Some Artist [Note]"))
            CHECK(view.TypeLibraryChar(ch));
        RenderPixels(view);
        CHECK(view.library_row_rects().size() == 1);
        if (!view.library_row_rects().empty()) {
            CHECK(click(view.library_row_rects().front()));
            CHECK(view.page() == View::Page::Artist && view.current_artist() == L"\u30df\u30e9");
        }
        CHECK(view.ClearLibrarySearch());
        CHECK(AtomicWriteBytes(mergePath, ""));
        view.SetArtistMerges(LoadArtistMerges(mergePath));
        RenderPixels(view);
        CHECK(view.library_row_rects().size() == 3);
        CHECK(view.ResolvePlaylist(View::kArtistList, &artist) == &artist);
        CHECK(artist.tracks.size() == 1 && artist.tracks.front().path == L"three.mp3");
    }

    // What scrobble.py prints: strings (with escapes), booleans, nulls, and the status the Last.fm section shows
    {
        const std::string reply = "{\"ok\": true, \"user_name\": \"lfm \\\"x\\\" \\u00e9 \xC3\xA9\", \"error\": null, \"n\": 3}";
        CHECK(JsonStringField(reply, "user_name") == L"lfm \"x\" \u00e9 \u00e9");
        CHECK(JsonStringField(reply, "error").empty() && JsonStringField(reply, "missing").empty() && JsonStringField(reply, "n").empty());
        bool value = false;
        CHECK(JsonBoolField(reply, "ok", value) && value);
        CHECK(!JsonBoolField(reply, "user_name", value) && !JsonBoolField(reply, "missing", value));
        CHECK(JsonStringField("{\"a\": \"unfinished", "a").empty() && JsonStringField("", "a").empty());
        ScrobbleState state;
        state.step = ScrobbleState::Working;
        CHECK(ParseScrobbleStatus("{\"service\": \"listenbrainz\", \"enabled\": true, \"connected\": true, \"user\": \"someone\", \"queued\": 0, \"last_error\": null}", state));
        CHECK(state.connected && state.on && state.user == L"someone" && state.error.empty() && state.step == ScrobbleState::Working);
        CHECK(ParseScrobbleStatus("{\"enabled\": false, \"connected\": true, \"user\": \"\", \"last_error\": \"HTTP 401: invalid ListenBrainz token\"}", state));
        CHECK(!state.on && state.connected && state.error == L"HTTP 401: invalid ListenBrainz token");
        CHECK(!ParseScrobbleStatus("not json", state) && !ParseScrobbleStatus("{\"user\": \"x\"}", state));
        CHECK(state.connected);  // a bad reply changes nothing
    }

    // Clicking the scroll bar moves the page there, and dragging it scrolls with the pointer
    {
        View sv;
        CHECK(ParseHome(kHome, sv.library));
        Action a;
        RECT mbtn = sv.menu_btn_rect();
        Render(sv, folder + L"\\scrollbar_home.png");
        mbtn = sv.menu_btn_rect();
        CHECK(sv.Click((mbtn.left + mbtn.right) / 2, (mbtn.top + mbtn.bottom) / 2, &a) && sv.menu_open());
        RECT mmr = sv.menu_rect();
        CHECK(sv.Click((mmr.left + mmr.right) / 2, mmr.bottom - 6 - 17 - 34, &a) && sv.page() == View::Page::Settings);
        Render(sv, folder + L"\\scrollbar_top.png");
        const int maxScroll = sv.content_height() - sv.view_height();
        RECT strip = sv.scrollbar_rect();
        CHECK(maxScroll > 100 && !IsRectEmpty(&strip) && sv.scroll() == 0);
        const int x = strip.right - 6;
        const int span = strip.bottom - strip.top;
        // the thumb sits at the top and is long here, so a click on it only takes hold; a click on the empty track below jumps
        CHECK(sv.Click(x, strip.top + span / 4, &a) && a.type == Action::None && sv.scroll() == 0);
        sv.MouseUp(x, strip.top + span / 4, &a);
        CHECK(sv.Click(x, strip.top + span * 9 / 10, &a) && a.type == Action::None);
        CHECK(sv.scroll() > 0);  // a click lower down on the track moves the page that way
        sv.MouseUp(x, strip.top + span * 9 / 10, &a);
        Render(sv, folder + L"\\scrollbar_middle.png");
        CHECK(sv.Click(x, strip.bottom - 1, &a) && sv.scroll() == maxScroll);
        sv.MouseUp(x, strip.bottom - 1, &a);
        Render(sv, folder + L"\\scrollbar_bottom.png");
        CHECK(sv.Click(x, strip.top + 1, &a) && sv.scroll() == 0);
        sv.MouseUp(x, strip.top + 1, &a);
        Render(sv, folder + L"\\scrollbar_top.png");
        // dragging: press on the thumb, move down, the page follows; after letting go it stays put
        CHECK(sv.Click(x, strip.top + 20, &a));
        const int grabbed = sv.scroll();
        sv.MouseMove(x, strip.top + 120, &a);
        CHECK(sv.scroll() > grabbed);
        const int dragged = sv.scroll();
        sv.MouseMove(x - 200, strip.top + 160, &a);  // sideways does not matter while held
        CHECK(sv.scroll() > dragged);
        sv.MouseUp(x, strip.top + 160, &a);
        const int released = sv.scroll();
        sv.MouseMove(x, strip.top + 300, &a);
        CHECK(sv.scroll() == released);
        // a click on the page itself, away from the bar, does not scroll it
        CHECK(sv.scroll() == released);
        Render(sv, folder + L"\\scrollbar_dragged.png");
        sv.Click((sv.main_rect().left + sv.main_rect().right) / 2, sv.main_rect().top + 4, &a);
        CHECK(sv.scroll() == released);
        // a page that fits has no bar to click
        RECT homeRc = sv.home_btn_rect();
        CHECK(sv.Click((homeRc.left + homeRc.right) / 2, (homeRc.top + homeRc.bottom) / 2, &a));
    }

    // ListenBrainz scrobbling: a Settings section to paste a token, plain "Scrobbling" under the seek bar, a way to turn it off
    {
        View sv;
        CHECK(ParseHome(kHome, sv.library));
        NowPlaying np;
        np.path = L"C:\\Music\\song.flac";
        np.title = L"Midnight Cruisin'";
        np.artist = L"Band";
        np.state = 2;
        sv.SetNowPlaying(np);
        Render(sv, folder + L"\\scrobble_home.png");
        Action a;
        RECT mbtn = sv.menu_btn_rect();
        CHECK(sv.Click((mbtn.left + mbtn.right) / 2, (mbtn.top + mbtn.bottom) / 2, &a) && sv.menu_open());
        RECT mmr = sv.menu_rect();
        CHECK(sv.Click((mmr.left + mmr.right) / 2, mmr.bottom - 6 - 17 - 34, &a) && sv.page() == View::Page::Settings);
        sv.MouseMove(500, 400);
        sv.Wheel(-2000);  // the scrobbling section is at the bottom of Settings
        Render(sv, folder + L"\\scrobble_setup.png");
        auto clickRc = [&](RECT rc) { return sv.Click((rc.left + rc.right) / 2, (rc.top + rc.bottom) / 2, &a); };
        RECT tokenRc = sv.scrobble_token_rect(), loginRc = sv.scrobble_login_rect();
        CHECK(!IsRectEmpty(&tokenRc) && !IsRectEmpty(&loginRc));
        CHECK(IsRectEmpty(&sv.scrobble_toggle_rect()) && IsRectEmpty(&sv.scrobble_note_rect()));  // nothing to turn off before connecting
        CHECK(!sv.scrobble_field_focused() && !sv.TypeScrobbleChar(L'a'));
        CHECK(!clickRc(loginRc) || a.type == Action::None);  // the button waits for a token
        CHECK(clickRc(tokenRc) && sv.scrobble_field_focused() && a.type == Action::None);
        CHECK(sv.TypeScrobbleChar(L'a') && sv.TypeScrobbleChar(L'b') && sv.scrobble_token() == L"ab");
        CHECK(sv.TypeScrobbleChar(L'\b') && sv.scrobble_token() == L"a");
        CHECK(!sv.TypeScrobbleChar(L'\r') && !sv.TypeScrobbleChar(L' ') && !sv.TypeScrobbleChar(1));
        CHECK(sv.ScrobblePaste(L"TOKEN-123") && sv.scrobble_token() == L"aTOKEN-123");
        CHECK(sv.ClearScrobbleField() && sv.scrobble_token().empty());
        CHECK(sv.ScrobblePaste(L" tok1 ") && sv.scrobble_token() == L"tok1");  // pasted spaces are not part of a token
        Render(sv, folder + L"\\scrobble_typing.png");
        CHECK(clickRc(sv.scrobble_login_rect()));
        CHECK(a.type == Action::ScrobbleConnect && a.path == L"tok1" && sv.scrobble.step == ScrobbleState::Working);
        CHECK(!sv.scrobble_field_focused());
        Render(sv, folder + L"\\scrobble_checking.png");
        CHECK(!clickRc(sv.scrobble_login_rect()) || a.type == Action::None);  // no second press while it checks

        sv.scrobble.step = ScrobbleState::Idle;
        sv.scrobble.error = L"invalid token";
        Render(sv, folder + L"\\scrobble_error.png");
        sv.ScrobbleLoggedIn(L"someone");
        CHECK(sv.scrobble_token().empty() && sv.scrobble.connected && sv.scrobble.on && sv.scrobble.error.empty());
        Render(sv, folder + L"\\scrobble_connected.png");
        CHECK(IsRectEmpty(&sv.scrobble_token_rect()) && !IsRectEmpty(&sv.scrobble_toggle_rect()));
        CHECK(clickRc(sv.scrobble_toggle_rect()));
        CHECK(a.type == Action::ScrobbleSetOn && a.track == 0 && !sv.scrobble.on);
        Render(sv, folder + L"\\scrobble_off.png");
        CHECK(IsRectEmpty(&sv.scrobble_note_rect()));  // no note under the seek bar while it is off
        CHECK(clickRc(sv.scrobble_toggle_rect()));
        CHECK(a.type == Action::ScrobbleSetOn && a.track == 1 && sv.scrobble.on);

        RECT homeRc = sv.home_btn_rect();
        CHECK(sv.Click((homeRc.left + homeRc.right) / 2, (homeRc.top + homeRc.bottom) / 2, &a) && sv.page() == View::Page::Home);
        Render(sv, folder + L"\\scrobble_bar.png");
        RECT note = sv.scrobble_note_rect();
        CHECK(!IsRectEmpty(&note) && note.right <= sv.now_bar_rect().right && note.top >= sv.now_bar_rect().top &&
              note.bottom <= sv.now_bar_rect().bottom);
        CHECK(note.top >= sv.seek_rect().bottom && note.left >= sv.seek_rect().left && note.right <= sv.seek_rect().right);  // under the seek bar
        CHECK(clickRc(note));
        CHECK(a.type == Action::ScrobbleSetOn && a.track == 0 && !sv.scrobble.on);
        Render(sv, folder + L"\\scrobble_bar_off.png");
        CHECK(IsRectEmpty(&sv.scrobble_note_rect()));
        NowPlaying idle;
        sv.SetNowPlaying(idle);
        sv.scrobble.on = true;
        Render(sv, folder + L"\\scrobble_bar_idle.png");
        CHECK(IsRectEmpty(&sv.scrobble_note_rect()));  // nothing playing, nothing to scrobble
    }

    {
        std::string path = __FILE__;
        std::ifstream source(path.substr(0, path.find_last_of("/\\") + 1) + "ui_view.cpp");
        CHECK(source.is_open());
        std::string line, paint;
        while (std::getline(source, line) && line.find("void View::PaintMiniPlayer(") == std::string::npos) {}
        while (std::getline(source, line) && line != "}")
            paint += line + '\n';
        CHECK(paint.find("Graphics g(&bitmap)") < paint.find("p.MiniPlayer(mouse)") &&
              paint.find("p.MiniPlayer(mouse)") < paint.find("BitBlt(dc,") &&
              paint.find("BitBlt(dc,") != std::string::npos);
        CHECK(paint.find("CreateDIBSection") == std::string::npos &&
              paint.find("CreateCompatibleDC") == std::string::npos);

        std::ifstream host(path.substr(0, path.find_last_of("/\\") + 1) + "ui_host.cpp");
        CHECK(host.is_open());
        std::string hostSource((std::istreambuf_iterator<char>(host)), {});
        CHECK(hostSource.find("CreateProcessW") == std::string::npos);
        const auto nextStart = hostSource.find("std::wstring HomeWindow::ResolveNextSongPath(");
        CHECK(nextStart != std::string::npos);
        if (nextStart != std::string::npos) {
            const auto next = hostSource.substr(nextStart, hostSource.find("\n}", nextStart) - nextStart);
            const auto current = next.find("CurrentItem()");
            CHECK(current != std::string::npos && next.find("Queue().Item(0)") < current);
        }
        const auto statsStart = hostSource.find("void HomeWindow::StartStats(");
        CHECK(statsStart != std::string::npos);
        if (statsStart != std::string::npos) {
            const auto stats = hostSource.substr(statsStart, hostSource.find("\n}", statsStart) - statsStart);
            CHECK(stats.find("engine_path.txt") != std::string::npos && stats.find("stats.py --period") != std::string::npos);
            CHECK(stats.find("LaunchEngineProcess(command, engine, CREATE_NO_WINDOW, startup, process, TRUE)") != std::string::npos);
            CHECK(stats.find("WaitForSingleObject") == std::string::npos && stats.find("ReadFile(") == std::string::npos);
        }
        const auto logStart = hostSource.find("std::ofstream OpenUiLog(");
        CHECK(logStart != std::string::npos);
        if (logStart != std::string::npos) {
            const auto log = hostSource.substr(logStart, hostSource.find("\n}", logStart) - logStart);
            CHECK(log.find("> 1024 * 1024") < log.find("MOVEFILE_REPLACE_EXISTING") &&
                  log.find("MOVEFILE_REPLACE_EXISTING") < log.find("std::ios::app") &&
                  log.find("std::ios::app") != std::string::npos);
        }
        int writers = 0;
        for (size_t at = 0; (at = hostSource.find("OpenUiLog(dir_)", at)) != std::string::npos; ++at)
            ++writers;
        CHECK(writers == 4);
    }

    {
        HDC target = CreateCompatibleDC(nullptr);
        HBITMAP bitmap = CreateBitmap(400, 150, 1, 32, nullptr);
        HGDIOBJ previous = SelectObject(target, bitmap);
        CHECK(previous != nullptr);
        const auto gdiObjects = [] { return GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS); };
        View mini;
        mini.SetMiniPlayerOpen(true);
        mini.PaintMiniPlayer(target, 352, 112, {});
        mini.SetMiniPlayerOpen(false);
        const DWORD baseline = gdiObjects();
        CHECK(baseline > 0);
        mini.SetMiniPlayerOpen(true);
        mini.PaintMiniPlayer(target, 352, 112, {});
        CHECK(gdiObjects() == baseline + 2);
        for (int i = 0; i < 4; ++i)
            mini.PaintMiniPlayer(target, 352, 112, {164, 72});
        CHECK(gdiObjects() == baseline + 2);
        mini.PaintMiniPlayer(target, 400, 150, {});
        CHECK(gdiObjects() == baseline + 2);
        CHECK(GetPixel(target, 399, 149) == RGB(mini.theme.surface.r, mini.theme.surface.g, mini.theme.surface.b));
        mini.SetMiniPlayerOpen(false);
        CHECK(gdiObjects() == baseline);
        {
            View closing;
            closing.PaintMiniPlayer(target, 352, 112, {});
            CHECK(gdiObjects() == baseline + 2);
        }
        CHECK(gdiObjects() == baseline);
        SelectObject(target, previous);
        DeleteObject(bitmap);
        DeleteDC(target);
    }

    View view;
    CHECK(ParseHome(kHome, view.library));
    CHECK(view.library.lists.size() == 5);
    CHECK(view.library.lists[0].tracks.size() == 3);
    CHECK(view.library.lists[2].tracks[0].title == L"\x83CA\x6C60\x3072\x307F\x3053");
    CHECK(view.library.lists[0].tracks[1].bpm == 137);

    Library broken;
    CHECK(ParseHome("garbage\nT\tonly\n\nP\tName\tkind\nT\tp\tt\ta\tg\t1\t2\r\n", broken));
    CHECK(broken.lists.size() == 1 && broken.lists[0].tracks.size() == 1);

    Theme custom;
    ApplyThemeJson("{\"accent\": \"#e8a23a\", \"bg\": \"#zzzzzz\", \"radius\": 18}", custom);
    CHECK(custom.accent.r == 0xe8 && custom.accent.g == 0xa2 && custom.accent.b == 0x3a);
    CHECK(custom.bg.r == Theme().bg.r);
    CHECK(custom.radius == 18);
    {
        // A picked colour survives being saved and read back, and text stays readable on any background
        Theme picked;
        const double red[3] = {0, 1, 1}, paper[3] = {40, 0.1, 0.95};
        PickThemeColor(picked, 0, red);
        PickThemeColor(picked, 1, paper);
        CHECK(picked.accent.r == 255 && picked.accent.g == 0 && picked.accent.b == 0);
        CHECK(picked.text.r < 60 && picked.bg.r > 230);
        Theme back;
        ApplyThemeJson(ThemeJson(picked), back);
        CHECK(back.accent.r == 255 && back.bg.r == picked.bg.r && back.surface2.g == picked.surface2.g);
    }

    // home
    Render(view, folder + L"\\home.png");
    CHECK(view.page() == View::Page::Home);
    CHECK(view.content_height() > 300);
    CHECK(!IsRectEmpty(&view.search_rect()));
    CHECK(IsRectEmpty(&view.search_caret_rect()));

    // top bar: Browse / Search, then Home
    Action action;
    {
        RECT br = view.browse_btn_rect();
        CHECK(!IsRectEmpty(&br));
        CHECK(view.Click((br.left + br.right) / 2, (br.top + br.bottom) / 2, &action));
    }
    Render(view, folder + L"\\search_browse.png");
    CHECK(view.page() == View::Page::Search);
    // Typing goes to the search box only after a click on it
    CHECK(!view.search_focused() && IsRectEmpty(&view.search_caret_rect()));
    RECT emptyBox = view.search_rect();
    CHECK(view.Click(emptyBox.left + 60, (emptyBox.top + emptyBox.bottom) / 2, &action) && view.search_focused());
    CHECK(view.KeyDown(VK_ESCAPE, &action) && !view.search_focused());
    view.Click(emptyBox.left + 60, (emptyBox.top + emptyBox.bottom) / 2, &action);
    Render(view, folder + L"\\search_browse.png");
    RECT emptyCaret = view.search_caret_rect();
    CHECK(!IsRectEmpty(&emptyBox) && !IsRectEmpty(&emptyCaret));
    CHECK(emptyCaret.top >= emptyBox.top && emptyCaret.bottom <= emptyBox.bottom);
    CHECK((emptyCaret.top - emptyBox.top) == (emptyBox.bottom - emptyCaret.bottom));
    CHECK((emptyCaret.top + emptyCaret.bottom) == (emptyBox.top + emptyBox.bottom));

    view.SetQuery(L"takanaka");
    Render(view, folder + L"\\search_results.png");
    CHECK(view.page() == View::Page::Search);
    RECT typedBox = view.search_rect();
    RECT typedCaret = view.search_caret_rect();
    CHECK(!IsRectEmpty(&typedCaret));
    CHECK(typedCaret.left > emptyCaret.left);
    CHECK(typedCaret.top >= typedBox.top && typedCaret.bottom <= typedBox.bottom);
    CHECK((typedCaret.top - typedBox.top) == (typedBox.bottom - typedCaret.bottom));
    CHECK((typedCaret.top + typedCaret.bottom) == (typedBox.top + typedBox.bottom));
    CHECK(typedCaret.top == emptyCaret.top && typedCaret.bottom == emptyCaret.bottom);

    View spaced = view;
    spaced.SetQuery(L"takanaka ");
    Render(spaced, folder + L"\\search_spaced.png");
    CHECK(spaced.search_caret_rect().left > typedCaret.left);
    CHECK((spaced.search_caret_rect().top - spaced.search_rect().top) ==
          (spaced.search_rect().bottom - spaced.search_caret_rect().bottom));

    // single-clicking a result row selects it without playing; double-clicking or Enter plays it
    Action played;
    int resultRowY = -1;
    for (int y = 150; y < 400 && resultRowY < 0; y += 4) {
        View probe = view;
        Action a;
        if (probe.Click(500, y, &a) && a.type == Action::None && probe.selected_track() >= 0) {
            resultRowY = y;
        }
    }
    CHECK(resultRowY > 0);
    if (resultRowY > 0) {
        Action sel;
        CHECK(view.Click(500, resultRowY, &sel));
        CHECK(sel.type == Action::None);
        CHECK(view.selected_list() >= 0 && view.selected_track() >= 0);
        Render(view, folder + L"\\selected_row.png");

        Action ent;
        view.KeyDown(VK_RETURN, &ent);
        CHECK(ent.type == Action::PlayTrack);
        CHECK(view.library.lists[ent.list].tracks[ent.track].artist == L"Masayoshi Takanaka");

        CHECK(view.DoubleClick(500, resultRowY, &played));
        CHECK(played.type == Action::PlayTrack);
        CHECK(view.library.lists[played.list].tracks[played.track].artist == L"Masayoshi Takanaka");
    }

    view.SetQuery(L"");
    Render(view, folder + L"\\search_browse.png");

    // back to Home, open the first shortcut tile
    {
        RECT hb = view.home_btn_rect();
        CHECK(!IsRectEmpty(&hb));
        CHECK(view.Click((hb.left + hb.right) / 2, (hb.top + hb.bottom) / 2, &action));
    }
    Render(view, folder + L"\\home.png");
    CHECK(view.page() == View::Page::Home);
    {
        RECT sb = view.search_rect();
        CHECK(view.Click((sb.left + sb.right) / 2, (sb.top + sb.bottom) / 2, &action));  // top bar search box opens Search
    }
    CHECK(view.page() == View::Page::Search);
    view.SetQuery(L"gob");
    CHECK(view.query() == L"gob");
    {
        RECT hb = view.home_btn_rect();
        CHECK(view.Click((hb.left + hb.right) / 2, (hb.top + hb.bottom) / 2, &action));  // Home clears it
    }
    CHECK(view.query().empty());
    CHECK(view.page() == View::Page::Home);
    CHECK(view.shortcut_tile_rects().empty());
    int calmX = 0, calmY = 0;
    CHECK(Find(view, &calmX, &calmY, [](View& v, int x, int y) {
        if (x < v.main_rect().left || x >= v.main_rect().right || y < v.main_rect().top || y >= v.main_rect().bottom)
            return false;
        View probe = v;
        Action a;
        return probe.Click(x, y, &a) && a.type == Action::OpenList && probe.page() == View::Page::Playlist &&
               probe.current_list() >= 0 && probe.library.lists[probe.current_list()].name == L"Calm Mix";
    }));
    CHECK(view.Click(calmX, calmY, &action));
    Render(view, folder + L"\\playlist.png");
    CHECK(view.page() == View::Page::Playlist);
    CHECK(view.library.lists[view.current_list()].name == L"Calm Mix");

    // play button
    {
        RECT playBtn = view.playlist_play_rect();
        CHECK(!IsRectEmpty(&playBtn));
        View probe = view;
        Action a;
        probe.Click((playBtn.left + playBtn.right) / 2, (playBtn.top + playBtn.bottom) / 2, &a);
        CHECK(a.type == Action::PlayList && a.list == view.current_list());
    }

    // back button in top bar returns Home
    {
        RECT backBtn = view.back_btn_rect();
        CHECK(!IsRectEmpty(&backBtn));
        CHECK(view.Click((backBtn.left + backBtn.right) / 2, (backBtn.top + backBtn.bottom) / 2, &action));
        CHECK(view.page() == View::Page::Home);
    }

    // empty library
    View empty;
    Render(empty, folder + L"\\empty.png");
    CHECK(empty.page() == View::Page::Home);

    // scrolling is clamped
    View tall;
    tall.library = view.library;
    Render(tall, folder + L"\\scroll.png");
    CHECK(!tall.Wheel(120));
    CHECK(tall.content_height() >= 0);

    // optional: render real data, e.g. test_ui <folder> <home.tsv>
    if (argc > 2) {
        View real;
        std::wstring file(argv[2], argv[2] + strlen(argv[2]));
        CHECK(LoadHomeFile(file, real.library));
        Render(real, folder + L"\\real_home.png");
        {
            // steady-state cost with the real library: warm the caches, then time frames as the mouse moves
            for (int i = 0; i < 3; ++i)
                RenderPixels(real, 1280, 800);
            LARGE_INTEGER freq{}, t0{}, t1{};
            QueryPerformanceFrequency(&freq);
            QueryPerformanceCounter(&t0);
            for (int i = 0; i < 20; ++i) {
                real.MouseMove(300 + i * 40, 150 + (i % 5) * 60);
                RenderPixels(real, 1280, 800);
            }
            QueryPerformanceCounter(&t1);
            printf("[test_ui] real_home steady paint_ms=%.2f\n",
                   (double)(t1.QuadPart - t0.QuadPart) * 1000.0 / (double)freq.QuadPart / 20.0);
        }
        if (!real.shortcut_tile_rects().empty()) {
            RECT rt = real.shortcut_tile_rects()[0];
            if (real.Click((rt.left + rt.right) / 2, (rt.top + rt.bottom) / 2, &action))
                Render(real, folder + L"\\real_playlist.png");
        }
    }

    // Typing in the sidebar's search stays quick with many albums and artists: it once walked every song for each one
    {
        View many;
        PlaylistItem songs{L"Your songs", L"library", {}};
        for (int i = 0; i < 2000; ++i) {
            std::wstring n = std::to_wstring(i);
            songs.tracks.push_back({L"C:\\m\\" + n + L".mp3", L"Song " + n, L"Artist " + n, L"", L"", 0, 100, L"Album " + n});
        }
        many.library.lists.push_back(songs);
        RenderPixels(many, 1280, 800);
        const RECT box = many.library_search_btn_rect();
        Action act{};
        CHECK(many.Click((box.left + box.right) / 2, (box.top + box.bottom) / 2, &act));
        CHECK(many.TypeLibraryChar(L'a'));
        const ULONGLONG from = GetTickCount64();
        RenderPixels(many, 1280, 800);
        const int took = (int)(GetTickCount64() - from);
        printf("sidebar search with 2000 albums and artists: %d ms\n", took);
        CHECK(took < 600);
    }

    // A copy given without the DJ shows no DJ in the library list
    {
        View with;
        CHECK(ParseHome(kHome, with.library));
        View without = with;
        SettingsState st = without.settings();
        st.dj = false;
        without.SetSettings(st);
        RenderPixels(with, 1280, 800);
        RenderPixels(without, 1280, 800);
        CHECK(!IsRectEmpty(&with.dj_btn_rect()));
        CHECK(IsRectEmpty(&without.dj_btn_rect()));
    }

    // Your songs + 600 songs + culling + scrolling
    {
        View big;
        CHECK(ParseHome(kHome, big.library));
        PlaylistItem lib{L"Your songs", L"library", {}};
        for (int i = 0; i < 600; ++i) {
            lib.tracks.push_back({L"C:\\Music\\song_" + std::to_wstring(i) + L".flac",
                                  L"Track " + std::to_wstring(i + 1),
                                  L"Artist " + std::to_wstring(i % 20 + 1),
                                  L"Electronic", L"", 120 + (i % 30), 180 + (i % 60)});
        }
        big.library.lists.push_back(std::move(lib));
        for (int p = 1; p <= 6; ++p)
            big.library.lists.push_back({L"My Playlist " + std::to_wstring(p), L"user", {big.library.lists[0].tracks[0]}});

        Render(big, folder + L"\\big_home.png");
        Action a;
        RECT songsRc = big.library_songs_rect();
        CHECK(!IsRectEmpty(&songsRc));
        CHECK(big.Click((songsRc.left + songsRc.right) / 2, (songsRc.top + songsRc.bottom) / 2, &a));
        CHECK(big.page() == View::Page::Playlist);
        CHECK(big.library.lists[big.current_list()].name == L"Your songs");
        CHECK(big.library.lists[big.current_list()].kind == L"library");
        Render(big, folder + L"\\big_songs.png");

        int fullHeight = big.content_height();
        CHECK(fullHeight > 600 * 52);
        CHECK(big.Wheel(-1200));
        Render(big, folder + L"\\big_songs_scrolled.png");
        CHECK(big.content_height() == fullHeight);
        // Hover over a row after scrolling and render for visual inspection
        big.MouseMove(500, 480);
        Render(big, folder + L"\\big_songs_hover.png");
    }

    // New playlist naming (first free number), active destination, add (no duplicates), remove, sidebar clicks
    {
        View uv;
        CHECK(ParseHome(kHome, uv.library));
        uv.library.lists.push_back({L"Your songs", L"library", uv.library.lists[0].tracks});
        Render(uv, folder + L"\\uv_init.png");

        // Open Your songs via sidebar
        Action a;
        RECT songsRc = uv.library_songs_rect();
        CHECK(!IsRectEmpty(&songsRc));
        CHECK(uv.Click((songsRc.left + songsRc.right) / 2, (songsRc.top + songsRc.bottom) / 2, &a));
        CHECK(uv.page() == View::Page::Playlist);
        CHECK(uv.library.lists[uv.current_list()].name == L"Your songs");
        Render(uv, folder + L"\\uv_yoursongs.png");

        // Click '+' on row 0 without any user playlist yet -> auto-creates My Playlist 1 as active destination
        int addX = uv.main_rect().right - 24 - 22;
        int row0Y = -1;
        for (int y = 350; y < H; y += 4) {
            View probe = uv;
            Action pa;
            if (probe.Click(addX, y, &pa) && pa.type == Action::AddTrack) {
                row0Y = y;
                break;
            }
        }
        CHECK(row0Y > 0);
        if (row0Y > 0) {
            Action add1;
            CHECK(uv.Click(addX, row0Y, &add1));
            CHECK(add1.type == Action::AddTrack);
            CHECK(add1.sourceList == uv.current_list());
            CHECK(add1.track == 0);
            CHECK(uv.library.lists[add1.list].name == L"My Playlist 1");
            CHECK(uv.library.lists[add1.list].kind == L"user");
            CHECK(uv.library.lists[add1.list].tracks.size() == 1);
            // Still on Your songs page
            CHECK(uv.library.lists[uv.current_list()].name == L"Your songs");

            // Clicking same '+' again does not duplicate
            Render(uv, folder + L"\\uv_added.png");
            Action dup;
            uv.Click(addX, row0Y, &dup);
            CHECK(dup.type == Action::None);
            CHECK(uv.library.lists[add1.list].tracks.size() == 1);
        }

        // Create button in Your Library header -> My Playlist 2
        RenderPixels(uv);
        RECT createRc = uv.library_create_rect();
        CHECK(!IsRectEmpty(&createRc));
        Action np2;
        CHECK(uv.Click((createRc.left + createRc.right) / 2, (createRc.top + createRc.bottom) / 2, &np2));
        CHECK(np2.type == Action::NewPlaylist);
        CHECK(uv.library.lists[np2.list].name == L"My Playlist 2");
        CHECK(uv.page() == View::Page::Playlist);
        CHECK(uv.current_list() == np2.list);
        Render(uv, folder + L"\\uv_new2.png");

        // Rename My Playlist 1 and create another -> first free number is 1
        for (auto& l : uv.library.lists)
            if (l.name == L"My Playlist 1")
                l.name = L"Road Trip";
        Render(uv, folder + L"\\uv_renamed.png");
        Action np1;
        createRc = uv.library_create_rect();
        CHECK(uv.Click((createRc.left + createRc.right) / 2, (createRc.top + createRc.bottom) / 2, &np1));
        CHECK(np1.type == Action::NewPlaylist);
        CHECK(uv.library.lists[np1.list].name == L"My Playlist 1");
        Render(uv, folder + L"\\uv_new1.png");

        // Click Road Trip in Your Library -> becomes active destination
        RECT roadTripRc{};
        for (const RECT& rr : uv.library_row_rects()) {
            View probe = uv;
            Action pa;
            if (probe.Click((rr.left + rr.right) / 2, (rr.top + rr.bottom) / 2, &pa) &&
                probe.page() == View::Page::Playlist && probe.current_list() >= 0 &&
                probe.library.lists[probe.current_list()].name == L"Road Trip") {
                roadTripRc = rr;
                break;
            }
        }
        CHECK(!IsRectEmpty(&roadTripRc));
        Action sel;
        CHECK(uv.Click((roadTripRc.left + roadTripRc.right) / 2, (roadTripRc.top + roadTripRc.bottom) / 2, &sel));
        CHECK(uv.page() == View::Page::Playlist);
        CHECK(uv.library.lists[uv.current_list()].name == L"Road Trip");
        int roadTripIdx = uv.current_list();

        // Go back to Your songs and add row 1 -> goes to Road Trip (active destination)
        songsRc = uv.library_songs_rect();
        CHECK(uv.Click((songsRc.left + songsRc.right) / 2, (songsRc.top + songsRc.bottom) / 2, &a));
        Render(uv, folder + L"\\uv_yoursongs2.png");
        if (row0Y > 0) {
            Action add2;
            CHECK(uv.Click(addX, row0Y + 56, &add2));
            CHECK(add2.type == Action::AddTrack);
            CHECK(add2.list == roadTripIdx);
            CHECK(add2.track == 1);
            CHECK(uv.library.lists[roadTripIdx].tracks.size() == 2);
        }

        // Open Road Trip via sidebar and remove row 0
        CHECK(uv.Click((roadTripRc.left + roadTripRc.right) / 2, (roadTripRc.top + roadTripRc.bottom) / 2, &a));
        CHECK(uv.current_list() == roadTripIdx);
        Render(uv, folder + L"\\uv_roadtrip.png");
        int remY = -1;
        for (int y = 350; y < H; y += 4) {
            View probe = uv;
            Action pa;
            if (probe.Click(addX, y, &pa) && pa.type == Action::RemoveTrack) {
                remY = y;
                break;
            }
        }
        CHECK(remY > 0);
        if (remY > 0) {
            Action rem;
            CHECK(uv.Click(addX, remY, &rem));
            CHECK(rem.type == Action::RemoveTrack);
            CHECK(rem.list == roadTripIdx);
            CHECK(rem.track == 0);
            CHECK(uv.library.lists[roadTripIdx].tracks.size() == 1);
            CHECK(uv.library.lists[roadTripIdx].tracks[0].title == L"Seven Goblins");
        }
    }

    // Sidebar with many playlists (clipping & wheel scroll)
    {
        View many;
        CHECK(ParseHome(kHome, many.library));
        for (int i = 1; i <= 25; ++i)
            many.library.lists.push_back({L"My Playlist " + std::to_wstring(i), L"user", {}});
        Render(many, folder + L"\\many_playlists.png");
        many.MouseMove(60, 400);
        CHECK(many.Wheel(-240));
        Render(many, folder + L"\\many_playlists_scrolled.png");
    }

    // Persistence round trip: unicode, tabs/newlines cleaned, empty list, missing file, atomic save
    {
        Library src;
        src.lists.push_back({L"Auto", L"repeat", {{L"C:\\x.flac", L"X", L"A", L"G", L"", 100, 100}}});
        src.lists.push_back({L"Empty\tList\nOne", L"user", {}});
        src.lists.push_back({L"Mix\r\nTwo", L"user", {{
            L"C:\\Music\\jp.flac",
            L"\x83CA\x6C60\t\x3072\x307F\n\x3053",
            L"\x6771\x5317\r\x65B0\x5E79\x7DDA",
            L"Jazz\tFusion",
            L"C:\\art\t1.png",
            128,
            245
        }}});

        std::wstring savePath = folder + L"\\user_playlists.tsv";
        CHECK(SaveUserPlaylistsFile(savePath, src));
        CHECK(GetFileAttributesW((savePath + L".tmp").c_str()) == INVALID_FILE_ATTRIBUTES);

        Library loaded;
        CHECK(LoadHomeFile(savePath, loaded));
        CHECK(loaded.lists.size() == 2);
        CHECK(loaded.lists[0].name == L"Empty List One");
        CHECK(loaded.lists[0].kind == L"user");
        CHECK(loaded.lists[0].tracks.empty());
        CHECK(loaded.lists[1].name == L"Mix  Two");
        CHECK(loaded.lists[1].kind == L"user");
        CHECK(loaded.lists[1].tracks.size() == 1);
        CHECK(loaded.lists[1].tracks[0].title == L"\x83CA\x6C60 \x3072\x307F \x3053");
        CHECK(loaded.lists[1].tracks[0].artist == L"\x6771\x5317 \x65B0\x5E79\x7DDA");
        CHECK(loaded.lists[1].tracks[0].genre == L"Jazz Fusion");
        CHECK(loaded.lists[1].tracks[0].art == L"C:\\art 1.png");
        CHECK(loaded.lists[1].tracks[0].bpm == 128);
        CHECK(loaded.lists[1].tracks[0].duration == 245);

        Library missing;
        CHECK(!LoadHomeFile(folder + L"\\nonexistent_playlists.tsv", missing));
    }

    // DJ line parser
    {
        DjLine line;
        CHECK(!ParseDjLine("", 0, line));
        CHECK(!ParseDjLine("{broken", 0, line));
        CHECK(!ParseDjLine("[]", 0, line));
        CHECK(!ParseDjLine("null", 0, line));
        CHECK(!ParseDjLine("{\"id\": true, \"text\": \"hi\"}", 0, line));
        CHECK(!ParseDjLine("{\"id\": \"1\", \"text\": \"hi\"}", 0, line));
        CHECK(!ParseDjLine("{\"id\": 1.5, \"text\": \"hi\"}", 0, line));
        CHECK(!ParseDjLine("{\"id\": 1}", 0, line));
        CHECK(!ParseDjLine("{\"text\": \"hi\"}", 0, line));
        CHECK(!ParseDjLine("{\"id\": 1, \"text\": 123}", 0, line));
        CHECK(!ParseDjLine("{\"id\": 1, \"text\": \"\"}", 0, line));
        CHECK(!ParseDjLine("{\"id\": 0, \"text\": \"zero\"}", 0, line));

        CHECK(ParseDjLine("{\"id\": 1, \"text\": \"Into the night.\", \"path\": \"C:\\\\a.flac\", \"at\": 1700000000}", 0, line));
        CHECK(line.id == 1);
        CHECK(line.text == L"Into the night.");

        // Unchanged or smaller id must not trigger
        CHECK(!ParseDjLine("{\"id\": 1, \"text\": \"Into the night.\"}", 1, line));
        CHECK(!ParseDjLine("{\"id\": 2, \"text\": \"Older.\"}", 5, line));

        // Escaped quotes, backslashes, unicode \uXXXX, surrogate pair, raw UTF-8, and trap string before real fields
        std::string tricky =
            "{\"path\":\"{\\\"id\\\":99,\\\"text\\\":\\\"fake\\\"}\","
            "\"nested\":{\"id\":88},"
            "\"text\":\"She said \\\"Hi\\\" \\\\ \\u2014 \\u83CA\\u6C60 \\uD83C\\uDFB5 \xE3\x81\xB2\xE3\x81\xBF\xE3\x81\x93\","
            "\"id\":7}";
        CHECK(ParseDjLine(tricky, 5, line));
        CHECK(line.id == 7);
        CHECK(line.text == L"She said \"Hi\" \\ \x2014 \x83CA\x6C60 \xD83C\xDFB5 \x3072\x307F\x3053");

        // path and audio fields
        CHECK(ParseDjLine("{\"id\": 8, \"text\": \"Next up.\", \"path\": \"C:\\\\Music\\\\b.flac\", \"audio\": \"C:\\\\App\\\\dj_voice.wav\"}", 7, line));
        CHECK(line.id == 8);
        CHECK(line.path == L"C:\\Music\\b.flac");
        CHECK(line.audio == L"C:\\App\\dj_voice.wav");

        // parsing a line without audio clears stale audio from previous struct
        CHECK(ParseDjLine("{\"id\": 9, \"text\": \"Fallback.\", \"path\": \"C:\\\\Music\\\\c.flac\"}", 8, line));
        CHECK(line.id == 9);
        CHECK(line.path == L"C:\\Music\\c.flac");
        CHECK(line.audio.empty());
    }

    // DJ command line builder (spaces, double quotes, backslashes, --prev) + CommandLineToArgvW round-trip
    {
        CHECK(BuildDjCommand(L"").empty());
        const std::wstring prefix = PythonCommand(L"dj.py ");
        auto roundTrip = [&prefix](const std::wstring& songPath) {
            std::wstring cmd = BuildDjCommand(songPath);
            CHECK(cmd.find(prefix) == 0);
            int argc = 0;
            LPWSTR* argv = CommandLineToArgvW(cmd.c_str(), &argc);
            CHECK(argv != nullptr);
            CHECK(argc == 3);
            if (argv && argc == 3) {
                CHECK(std::wstring(argv[1]) == L"dj.py");
                CHECK(std::wstring(argv[2]) == songPath);
            }
            if (argv)
                LocalFree(argv);
            return cmd;
        };
        CHECK(roundTrip(L"C:\\Music\\a.flac") == prefix + L"\"C:\\Music\\a.flac\"");
        CHECK(roundTrip(L"C:\\My Music\\Chill Mix\\01 Track.flac") == prefix + L"\"C:\\My Music\\Chill Mix\\01 Track.flac\"");
        roundTrip(L"C:\\My Music\\Say \"Hi\" \\\"Test\".flac");
        roundTrip(L"C:\\Music\\Trailing\\");

        std::wstring nextPath = L"C:\\My Music\\Next \"Song\"\\.flac";
        std::wstring prevPath = L"C:\\My Music\\Prev \"Track\"\\";
        std::wstring cmdPrev = BuildDjCommand(nextPath, prevPath);
        CHECK(cmdPrev.find(prefix) == 0);
        int argc = 0;
        LPWSTR* argv = CommandLineToArgvW(cmdPrev.c_str(), &argc);
        CHECK(argv != nullptr && argc == 5);
        if (argv && argc == 5) {
            CHECK(std::wstring(argv[1]) == L"dj.py");
            CHECK(std::wstring(argv[2]) == nextPath);
            CHECK(std::wstring(argv[3]) == L"--prev");
            CHECK(std::wstring(argv[4]) == prevPath);
        }
        if (argv)
            LocalFree(argv);
    }

    // Caption typewriter reveal (~28 cps) and synthesized speech level
    {
        std::wstring cap = L"Late night drive into calm ambient textures.";
        CHECK(DjRevealCount(cap, -0.5) == 0);
        CHECK(DjRevealCount(cap, 0.0) == 0);
        CHECK(DjRevealCount(cap, std::numeric_limits<double>::quiet_NaN()) == 0);
        CHECK(DjRevealCount(cap, 0.5) == 14);
        CHECK(DjRevealCount(cap, 1.0) == 28);
        CHECK(DjRevealCount(cap, 3.0) == cap.size());
        CHECK(DjRevealCount(cap, std::numeric_limits<double>::infinity()) == cap.size());

        // Never splits a UTF-16 surrogate pair
        std::wstring withPair = L"A\xD83C\xDFB5Z";
        size_t partial = DjRevealCount(withPair, 2.0 / 28.0);
        CHECK(partial == 3);

        double minL = 1.0, maxL = 0.0;
        for (int i = 0; i < 60; ++i) {
            double l = DjSynthesizeLevel(i * 0.05);
            CHECK(l >= 0.0 && l <= 1.0);
            minL = std::min(minL, l);
            maxL = std::max(maxL, l);
        }
        CHECK(maxL - minL > 0.3);
    }

    // Volume duck (35%) and exact restore
    {
        VolumeDuck duck;
        CHECK(!duck.active());
        float v = 0.0f;
        CHECK(!duck.End(&v));

        CHECK(duck.Begin(0.80f, &v));
        CHECK(duck.active());
        CHECK(std::fabs(v - 0.80f * kDuckLevel) < 1e-6f);

        // Second Begin while active does not overwrite original volume
        float v2 = 99.0f;
        CHECK(!duck.Begin(v, &v2));

        float restored = 0.0f;
        CHECK(duck.End(&restored));
        CHECK(!duck.active());
        CHECK(restored == 0.80f);

        // Zero volume edge case
        CHECK(duck.Begin(0.0f, &v));
        CHECK(v == 0.0f);
        CHECK(duck.End(&restored));
        CHECK(restored == 0.0f);

        // Update while active changes restored target and keeps 35% duck
        CHECK(!duck.Update(0.5f, &v));
        CHECK(duck.Begin(0.80f, &v));
        CHECK(duck.Update(0.50f, &v));
        CHECK(std::fabs(v - 0.50f * kDuckLevel) < 1e-6f);
        CHECK(std::fabs(duck.saved() - 0.50f) < 1e-6f);
        CHECK(duck.End(&restored));
        CHECK(std::fabs(restored - 0.50f) < 1e-6f);
    }

    // Full-width layout, Top bar, collapsible Your Library, DJ entry, steady speaking border, Now Playing right panel, narrow window
    {
        LayoutRects narrowLayout = ComputeLayout(900, 720);
        CHECK(narrowLayout.sidebarCollapsed);
        CHECK(narrowLayout.topBar.top == 8 && narrowLayout.topBar.bottom - narrowLayout.topBar.top == 52);
        CHECK(narrowLayout.main.top == narrowLayout.topBar.bottom + 8);
        CHECK(narrowLayout.main.right == 900 - 8);
        CHECK(narrowLayout.nowBar.left == 8 && narrowLayout.nowBar.right == 900 - 8);
        CHECK(narrowLayout.nowBar.bottom == 720 - 8 && narrowLayout.nowBar.bottom - narrowLayout.nowBar.top == 80);
        CHECK(narrowLayout.sidebar.bottom == narrowLayout.nowBar.top - 8);
        CHECK(narrowLayout.main.bottom == narrowLayout.nowBar.top - 8);

        LayoutRects wideLayout = ComputeLayout(1280, 800, true);
        CHECK(!wideLayout.sidebarCollapsed);
        CHECK(!IsRectEmpty(&wideLayout.rightPanel));
        CHECK(wideLayout.rightPanel.right == 1280 - 8);
        CHECK(wideLayout.main.right == wideLayout.rightPanel.left - 8);
        CHECK(wideLayout.nowBar.left == 8 && wideLayout.nowBar.right == 1280 - 8);
        CHECK(wideLayout.nowBar.bottom - wideLayout.nowBar.top == 80);

        // Home top row: daily title rotation, frequent song tiles, click -> PlayList(list, track), empty/missing collapse,
        // and absence from sidebar and search
        {
            const std::vector<std::wstring> expected = {
                L"Jump back in",
                L"Back to the music",
                L"Jump in",
                L"Where were we?",
                L"Run it back",
                L"Pick up where you left off",
                L"Back for more",
                L"Your usual",
                L"Press play on these",
                L"Right where you left it",
            };
            std::set<std::wstring> seen;
            for (int d = 0; d < 10; ++d) {
                std::wstring title = HomeRowTitle(d);
                CHECK(title == expected[(size_t)d]);
                CHECK(HomeRowTitle(d) == title);
                CHECK(HomeRowTitle(d + 10) == title);
                seen.insert(title);
            }
            CHECK(seen.size() == 10);
            for (int bad : {0, -1, -9, -10, -11, -1000, std::numeric_limits<int>::min()}) {
                std::wstring title = HomeRowTitle(bad);
                CHECK(std::find(expected.begin(), expected.end(), title) != expected.end());
            }
            CHECK(HomeRowTitle(-1) == expected[9]);
            CHECK(HomeRowTitle(-10) == expected[0]);

            auto makeLib = [](int freqCount, bool includeFreqList, bool includeLibraryList) {
                Library lib;
                TrackItem dailyTrack{L"C:\\Music\\daily.flac", L"Daily Track", L"Daily Artist", L"Pop", L"", 110, 200};
                lib.lists.push_back({L"DJ", L"dj", {dailyTrack}});
                if (includeFreqList) {
                    PlaylistItem freq{L"Played lately", L"frequent", {}};
                    for (int i = 0; i < freqCount; ++i) {
                        std::wstring n = std::to_wstring(i + 1);
                        freq.tracks.push_back({L"C:\\Music\\freq_" + n + L".flac", L"Freq Song " + n,
                                               L"Freq Artist " + n, L"Jazz", L"", 100, 180, L"Freq Album " + n});
                    }
                    lib.lists.push_back(std::move(freq));
                }
                for (int i = 1; i <= 6; ++i)
                    lib.lists.push_back({L"Daily Mix " + std::to_wstring(i), L"daily", {dailyTrack}});
                if (includeLibraryList)
                    lib.lists.push_back({L"Your songs", L"library", {dailyTrack}});
                return lib;
            };

            View withFreq;
            withFreq.SetLibrary(makeLib(6, true, true));
            auto freqPx = RenderPixels(withFreq, 1280, 800);
            const auto tiles = withFreq.shortcut_tile_rects();
            CHECK(tiles.size() == 4);
            if (tiles.size() == 4) {
                for (int i = 0; i < 4; ++i) {
                    CHECK(tiles[i].top == tiles[0].top && tiles[i].bottom == tiles[0].bottom);
                    if (i > 0)
                        CHECK(tiles[i].left > tiles[i - 1].right);
                    Action play;
                    withFreq.Click((tiles[i].left + tiles[i].right) / 2, (tiles[i].top + tiles[i].bottom) / 2, &play);
                    CHECK(play.type == Action::PlayTrack && play.list == 1 && play.track == i);
                    CHECK(withFreq.page() == View::Page::Home);
                }
                int headingInk = 0;
                for (int y = tiles[0].top - 36; y < tiles[0].top - 4; ++y) {
                    for (int x = tiles[0].left; x < tiles[0].left + 260; ++x) {
                        uint32_t px = freqPx[(size_t)y * 1280 + (size_t)x];
                        int r = (px >> 16) & 0xff, g = (px >> 8) & 0xff, b = px & 0xff;
                        if (r > 180 && g > 175 && b > 165)
                            ++headingInk;
                    }
                }
                CHECK(headingInk > 20);
                RECT t1 = tiles[1];
                CHECK(withFreq.MouseMove((t1.left + t1.right) / 2, (t1.top + t1.bottom) / 2));
                auto hoverPx = RenderPixels(withFreq, 1280, 800);
                int emberPx = 0;
                for (int y = t1.top; y < t1.bottom; ++y) {
                    for (int x = t1.right - 42; x < t1.right - 6; ++x) {
                        uint32_t px = hoverPx[(size_t)y * 1280 + (size_t)x];
                        int r = (px >> 16) & 0xff, g = (px >> 8) & 0xff, b = px & 0xff;
                        if (std::abs(r - 232) <= 4 && std::abs(g - 118) <= 4 && std::abs(b - 92) <= 4)
                            ++emberPx;
                    }
                }
                CHECK(emberPx > 20);
                withFreq.MouseMove(-1, -1);
                for (int y = tiles[0].bottom + 8; y < withFreq.main_rect().bottom - 4; y += 12) {
                    for (int x = withFreq.main_rect().left + 12; x < withFreq.main_rect().right - 12; x += 24) {
                        View probe = withFreq;
                        Action a;
                        probe.Click(x, y, &a);
                        CHECK(a.list != 1);
                    }
                }
            }
            CHECK(!withFreq.home_show_all_rects().empty());
            const int madeForYouWithFreq = withFreq.home_show_all_rects().empty() ? 0 : withFreq.home_show_all_rects()[0].top;
            const int heightWithFreq = withFreq.content_height();

            RenderPixels(withFreq, 1100, 720);
            CHECK(withFreq.shortcut_tile_rects().size() == 3);

            View twoFreq;
            twoFreq.SetLibrary(makeLib(2, true, true));
            RenderPixels(twoFreq, 1280, 800);
            CHECK(twoFreq.shortcut_tile_rects().size() == 2);

            View noFreq;
            noFreq.SetLibrary(makeLib(0, false, true));
            RenderPixels(noFreq, 1280, 800);
            CHECK(noFreq.shortcut_tile_rects().empty());
            CHECK(!noFreq.home_show_all_rects().empty());
            if (!noFreq.home_show_all_rects().empty()) {
                CHECK(noFreq.home_show_all_rects()[0].top < madeForYouWithFreq);
                CHECK(noFreq.home_show_all_rects()[0].top - noFreq.home_add_rect().bottom < 30);
            }
            CHECK(noFreq.content_height() < heightWithFreq);

            View emptyFreq;
            emptyFreq.SetLibrary(makeLib(0, true, true));
            RenderPixels(emptyFreq, 1280, 800);
            CHECK(emptyFreq.shortcut_tile_rects().empty());
            CHECK(!emptyFreq.home_show_all_rects().empty() && !noFreq.home_show_all_rects().empty());
            if (!emptyFreq.home_show_all_rects().empty() && !noFreq.home_show_all_rects().empty())
                CHECK(emptyFreq.home_show_all_rects()[0].top == noFreq.home_show_all_rects()[0].top);
            CHECK(emptyFreq.content_height() == noFreq.content_height());

            for (bool withLib : {true, false}) {
                View lv;
                lv.SetLibrary(makeLib(4, true, withLib));
                RenderPixels(lv, 1280, 800);
                for (const RECT& rr : lv.library_row_rects()) {
                    View probe = lv;
                    Action a;
                    probe.Click((rr.left + rr.right) / 2, (rr.top + rr.bottom) / 2, &a);
                    CHECK(!(probe.page() == View::Page::Playlist && probe.current_list() == 1));
                    CHECK(probe.current_artist().find(L"Freq Artist") == std::wstring::npos);
                    CHECK(probe.current_album().find(L"Freq Album") == std::wstring::npos);
                }
                Action sa;
                RECT lsb = lv.library_search_btn_rect();
                CHECK(lv.Click((lsb.left + lsb.right) / 2, (lsb.top + lsb.bottom) / 2, &sa));
                for (wchar_t ch : std::wstring(L"Played lately"))
                    CHECK(lv.TypeLibraryChar(ch));
                RenderPixels(lv, 1280, 800);
                CHECK(lv.library_row_rects().empty());
                CHECK(lv.ClearLibrarySearch());
                for (const wchar_t* q : {L"Played lately", L"Freq Song", L"Freq Artist", L"Freq Album"}) {
                    lv.SetQuery(q);
                    RenderPixels(lv, 1280, 800);
                    RECT mr = lv.main_rect();
                    for (int y = mr.top + 10; y < mr.bottom - 10; y += 12) {
                        for (int x = mr.left + 12; x < mr.right - 12; x += 24) {
                            View probe = lv;
                            Action a;
                            probe.Click(x, y, &a);
                            CHECK(probe.selected_track() == -1 && a.type == Action::None &&
                                  probe.page() == View::Page::Search);
                        }
                    }
                }
            }
        }

        // Now Playing view: opens in collapsible Right Panel beside main when window is wide enough
        {
            LayoutRects closed = ComputeLayout(W, H, false);
            LayoutRects opened = ComputeLayout(W, H, true);
            CHECK(IsRectEmpty(&closed.nowView));
            CHECK(opened.nowView.right == W - 8 && opened.nowView.top == opened.main.top);
            CHECK(opened.nowView.bottom == opened.nowBar.top - 8);
            CHECK(opened.main.right == opened.nowView.left - 8);
            CHECK(IsRectEmpty(&ComputeLayout(600, 600, true).nowView));
            CHECK(!IsRectEmpty(&ComputeLayout(700, 600, true).nowView));

            View npView;
            CHECK(ParseHome(kHome, npView.library));
            NowPlaying np{L"C:\\Music\\b.flac", L"Seven Goblins", L"Masayoshi Takanaka", 42.0, 192.0, 2, 0.72f, true, true};
            npView.SetNowPlaying(np);
            Render(npView, folder + L"\\now_view_closed.png");
            RECT toggle = npView.now_view_btn_rect();
            CHECK(!IsRectEmpty(&toggle) && IsRectEmpty(&npView.now_view_rect()));
            Action toggleAct;
            CHECK(npView.Click((toggle.left + toggle.right) / 2, (toggle.top + toggle.bottom) / 2, &toggleAct));
            CHECK(toggleAct.type == Action::ToggleNowView && npView.now_view_open());
            Render(npView, folder + L"\\now_view_open.png");
            CHECK(!IsRectEmpty(&npView.now_view_rect()));
            CHECK(npView.now_view_rect().right == W - 8 && npView.main_rect().right == npView.now_view_rect().left - 8);
            {
                // Top bar & sidebar remain usable while Right Panel is open
                RECT br = npView.browse_btn_rect();
                Action navAct;
                CHECK(npView.Click((br.left + br.right) / 2, (br.top + br.bottom) / 2, &navAct));
                CHECK(npView.page() == View::Page::Search && npView.now_view_open());
                RECT hb = npView.home_btn_rect();
                CHECK(npView.Click((hb.left + hb.right) / 2, (hb.top + hb.bottom) / 2, &navAct));
                CHECK(npView.page() == View::Page::Home);

                // Escape closes it, and the bar button brings it back
                Action esc;
                CHECK(npView.KeyDown(VK_ESCAPE, &esc));
                CHECK(esc.type == Action::ToggleNowView && !npView.now_view_open());
                Render(npView, folder + L"\\now_view_closed_by_esc.png");
                RECT again = npView.now_view_btn_rect();
                CHECK(npView.Click((again.left + again.right) / 2, (again.top + again.bottom) / 2, &esc) && npView.now_view_open());
                Render(npView, folder + L"\\now_view_open.png");
                // The close X at the panel's top right closes it too
                Action closeAct;
                RECT cls = npView.now_view_close_rect();
                CHECK(!IsRectEmpty(&cls));
                CHECK(npView.Click((cls.left + cls.right) / 2, (cls.top + cls.bottom) / 2, &closeAct));
                CHECK(closeAct.type == Action::ToggleNowView && !npView.now_view_open());
                Render(npView, folder + L"\\now_view_closed_by_button.png");
                CHECK(npView.Click((again.left + again.right) / 2, (again.top + again.bottom) / 2, &closeAct) && npView.now_view_open());
                Render(npView, folder + L"\\now_view_open.png");
            }
            DjState talking;
            talking.enabled = true;
            talking.speaking = true;
            talking.caption = L"The night keeps getting quieter, and I like it.";
            talking.captionAge = 5.0;
            npView.SetDj(talking);
            Render(npView, folder + L"\\now_view_dj_caption.png");
            NowPlaying none{};
            npView.SetNowPlaying(none);
            Render(npView, folder + L"\\now_view_nothing.png");
            toggle = npView.now_view_btn_rect();
            CHECK(npView.Click((toggle.left + toggle.right) / 2, (toggle.top + toggle.bottom) / 2, &toggleAct));
            CHECK(toggleAct.type == Action::ToggleNowView && !npView.now_view_open());
            Render(npView, folder + L"\\now_view_closed_again.png");
            CHECK(IsRectEmpty(&npView.now_view_rect()));
        }

        View djView;
        CHECK(ParseHome(kHome, djView.library));
        NowPlaying initNp{L"C:\\Music\\b.flac", L"Seven Goblins", L"Masayoshi Takanaka", 42.0, 192.0, 2, 0.72f, true, true};
        djView.SetNowPlaying(initNp);
        CHECK(djView.page() == View::Page::Home);
        CHECK(!djView.dj().enabled);
        Render(djView, folder + L"\\home_sidebar_dj.png");
        CHECK(djView.main_rect().right == W - 8);
        CHECK(IsRectEmpty(&djView.dj_next_rect()));
        CHECK(IsRectEmpty(&djView.dj_off_rect()));

        // Top-right corner of main pane must NOT activate DJ
        Action headerMiss;
        djView.Click(djView.main_rect().right - 58, djView.main_rect().top + 16, &headerMiss);
        CHECK(headerMiss.type == Action::None && !djView.dj().enabled && djView.page() == View::Page::Home);

        // While the DJ is still loading its entry is grayed out and does nothing
        {
            DjState loading = djView.dj();
            loading.ready = false;
            CHECK(djView.SetDj(loading));
            CHECK(!djView.SetDj(loading));
            Render(djView, folder + L"\\home_dj_loading.png");
            RECT waitBtn = djView.dj_btn_rect();
            Action waitAct;
            djView.Click((waitBtn.left + waitBtn.right) / 2, (waitBtn.top + waitBtn.bottom) / 2, &waitAct);
            CHECK(waitAct.type == Action::None && !djView.dj().enabled && djView.page() == View::Page::Home);
            CHECK(IsRectEmpty(&djView.dj_btn_rect()) == false);
            loading.ready = true;
            CHECK(djView.SetDj(loading));
            Render(djView, folder + L"\\home_dj_ready.png");
            CHECK(DjReadyNow(false, false, 0.0));
            CHECK(!DjReadyNow(true, false, 10.0));
            CHECK(DjReadyNow(true, true, 10.0));
            CHECK(DjReadyNow(true, false, 151.0));
        }

        // Sidebar DJ entry sits inside Your Library under Liked Songs -> opens DJ screen & activates DJ
        RECT djBtn = djView.dj_btn_rect();
        CHECK(!IsRectEmpty(&djBtn));
        CHECK(djBtn.left >= djView.sidebar_rect().left && djBtn.right <= djView.sidebar_rect().right);
        CHECK(djBtn.top >= djView.library_liked_rect().bottom);
        int djBtnX = (djBtn.left + djBtn.right) / 2;
        int djBtnY = (djBtn.top + djBtn.bottom) / 2;
        Action openAct;
        CHECK(djView.Click(djBtnX, djBtnY, &openAct));
        CHECK(openAct.type == Action::ActivateDj);
        CHECK(djView.page() == View::Page::Dj);
        CHECK(djView.dj().enabled);
        CHECK(djView.main_rect().right == W - 8);
        CHECK(!djView.now_playing().shuffle);
        CHECK(djView.now_playing().repeat);
        {
            // After the first song starts the DJ screen keeps its album art (except while the DJ speaks)
            const DjState savedDj = djView.dj();
            DjState withArt = savedDj;
            withArt.art = true;
            withArt.speaking = false;
            CHECK(djView.SetDj(withArt));
            CHECK(djView.page() == View::Page::Dj);
            Render(djView, folder + L"\\dj_screen_art.png");
            withArt.speaking = true;
            djView.SetDj(withArt);
            Render(djView, folder + L"\\dj_screen_art_speaking.png");
            djView.SetDj(savedDj);
        }

        // Back arrow returns to Home while DJ keeps running in the background (Ember marker stays on sidebar DJ entry)
        Render(djView, folder + L"\\dj_screen_idle.png");
        // Shuffle button is drawn dimmed, shown off, and not clickable while DJ is on; repeat still toggles
        RECT shufRc = djView.shuffle_rect();
        RECT repRc = djView.repeat_rect();
        CHECK(!IsRectEmpty(&shufRc));
        int shufX = (shufRc.left + shufRc.right) / 2;
        int shufY = (shufRc.top + shufRc.bottom) / 2;
        int repX = (repRc.left + repRc.right) / 2;
        int repY = (repRc.top + repRc.bottom) / 2;
        CHECK(!djView.MouseMove(shufX, shufY));
        Action shufBlocked;
        CHECK(!djView.Click(shufX, shufY, &shufBlocked));
        CHECK(shufBlocked.type == Action::None && !djView.now_playing().shuffle);
        CHECK(!djView.DoubleClick(shufX, shufY, &shufBlocked));
        CHECK(shufBlocked.type == Action::None && !djView.now_playing().shuffle);
        Action repToggle;
        CHECK(djView.Click(repX, repY, &repToggle));
        CHECK(repToggle.type == Action::ToggleRepeat && djView.now_playing().repeatOne);  // the list -> the song
        CHECK(djView.Click(repX, repY, &repToggle));
        CHECK(repToggle.type == Action::ToggleRepeat && !djView.now_playing().repeat && !djView.now_playing().repeatOne);
        CHECK(djView.Click(repX, repY, &repToggle));
        CHECK(repToggle.type == Action::ToggleRepeat && djView.now_playing().repeat && !djView.now_playing().repeatOne);
        djView.MouseMove(-1, -1);
        Render(djView, folder + L"\\now_dj_shuffle_disabled.png");

        RECT backRc = djView.dj_back_rect();
        CHECK(!IsRectEmpty(&backRc));
        Action backAct;
        CHECK(djView.Click((backRc.left + backRc.right) / 2, (backRc.top + backRc.bottom) / 2, &backAct));
        CHECK(backAct.type == Action::None);
        CHECK(djView.page() == View::Page::Home);
        CHECK(djView.dj().enabled);
        Render(djView, folder + L"\\home_dj_on.png");

        // While off the DJ screen, clock/level ticks update state without forcing repaints; disabling still repaints sidebar marker
        CHECK(!djView.SetDj({true, true, 0.8, 0.5, L"Background.", 0.4, false}));
        CHECK(djView.dj().clock == 0.8);
        CHECK(djView.SetDj({false, false, 0.8, 0.0, L"", 0.0, false}));
        CHECK(djView.SetDj({true, false, 0.8, 0.0, L"", 0.0, false}));

        // Clicking sidebar DJ entry while DJ is already on returns to DJ screen without re-activating
        Action reopenAct;
        CHECK(djView.Click(djBtnX, djBtnY, &reopenAct));
        CHECK(reopenAct.type == Action::None);
        CHECK(djView.page() == View::Page::Dj);
        CHECK(djView.dj().enabled);

        // Clicking top bar Home from DJ screen returns to Home while DJ stays active
        Action homeNav;
        RECT homeBtn = djView.home_btn_rect();
        CHECK(djView.Click((homeBtn.left + homeBtn.right) / 2, (homeBtn.top + homeBtn.bottom) / 2, &homeNav));
        CHECK(homeNav.type == Action::None);
        CHECK(djView.page() == View::Page::Home && djView.dj().enabled);
        CHECK(djView.Click(djBtnX, djBtnY, &reopenAct));
        CHECK(djView.page() == View::Page::Dj);

        // Idle (Listening) via SetDj
        DjState st{true, false, 1.2, 0.0, L"", 0.0};
        CHECK(djView.SetDj(st));
        CHECK(!djView.SetDj(st));
        Render(djView, folder + L"\\dj_idle.png");
        CHECK(djView.main_rect().right == W - 8);

        // Idle ignores level changes
        st.level = 0.7;
        CHECK(!djView.SetDj(st));

        // Speaking at three clock values
        std::wstring spoken = L"Easing down from Masayoshi Takanaka into Slow Rain for the late night drive.";
        st = {true, true, 0.35, 0.35, spoken, 0.6};
        CHECK(djView.SetDj(st));
        Render(djView, folder + L"\\dj_speaking_1.png");

        st.clock = 1.10;
        st.level = 0.92;
        st.captionAge = 1.6;
        CHECK(djView.SetDj(st));
        Render(djView, folder + L"\\dj_speaking_2.png");

        st.clock = 2.40;
        st.level = 0.58;
        st.captionAge = 5.0;
        CHECK(djView.SetDj(st));
        Render(djView, folder + L"\\dj_speaking_3.png");

        // Caption already fully revealed -> advancing captionAge alone with same clock is not visible
        st.captionAge = 8.0;
        CHECK(!djView.SetDj(st));

        // Long caption (wrapped, max 5 lines)
        DjState longSt{
            true,
            true,
            1.7,
            0.75,
            L"Shifting out of those bright guitar lines from Seven Goblins into something much quieter for the rest of the "
            L"evening, letting the tempo settle right back down around seventy beats per minute while the rain keeps falling "
            L"outside the window and the room stays dim.",
            20.0,
            true};
        CHECK(djView.SetDj(longSt));
        Render(djView, folder + L"\\dj_long_caption.png");

        // Click Off button on DJ screen -> ToggleDj, stays on DJ screen in Off state, shuffle becomes clickable again
        Action tog;
        RECT offRc = djView.dj_off_rect();
        CHECK(!IsRectEmpty(&offRc));
        int btnX = (offRc.left + offRc.right) / 2;
        int btnY = (offRc.top + offRc.bottom) / 2;
        CHECK(djView.Click(btnX, btnY, &tog));
        CHECK(tog.type == Action::ToggleDj);
        CHECK(!djView.dj().enabled);
        CHECK(djView.page() == View::Page::Dj);
        Render(djView, folder + L"\\dj_screen_off.png");
        CHECK(IsRectEmpty(&djView.dj_off_rect()));
        {
            RECT startRc = djView.dj_next_rect();
            CHECK(!IsRectEmpty(&startRc));
            View restartProbe = djView;
            Action startAct;
            CHECK(restartProbe.Click((startRc.left + startRc.right) / 2, (startRc.top + startRc.bottom) / 2, &startAct));
            CHECK((startAct.type == Action::ActivateDj || startAct.type == Action::ToggleDj) && restartProbe.dj().enabled);
        }
        CHECK(djView.main_rect().right == W - 8);
        Action shufRestored;
        CHECK(djView.Click(shufX, shufY, &shufRestored));
        CHECK(shufRestored.type == Action::ToggleShuffle && djView.now_playing().shuffle);

        // While disabled, clock/level/speaking/captionAge changes are not visible
        DjState offTick{false, true, 9.9, 0.8, L"ignored", 1.5};
        CHECK(!djView.SetDj(offTick));

        // Custom theme recolors the ring/accent button
        View themed = djView;
        themed.theme.bg = {24, 18, 14};
        themed.theme.surface = {36, 28, 22};
        themed.theme.surface2 = {52, 40, 32};
        themed.theme.accent = {232, 162, 58};
        themed.SetDj({true, true, 1.1, 0.8, L"Warm amber late-night spin.", 5.0, true});
        Render(themed, folder + L"\\dj_custom_theme.png");

        // Redesigned DJ screen invariants: Top Bar stays intact, no caption/status text, steady idle/speaking border (no pulsing rings),
        // dimmed off art, full-bleed song cover background + animated song-change fade, and compact layout
        {
            auto chan = [](uint32_t px, int shift) { return (int)((px >> shift) & 0xFF); };
            auto luma = [&](uint32_t px) { return chan(px, 16) + chan(px, 8) + chan(px, 0); };

            View dv;
            CHECK(ParseHome(kHome, dv.library));
            NowPlaying songA{L"C:\\Music\\a.flac", L"Sexy Eyes", L"Dr. Hook", 25.0, 180.0, 2, 0.7f};
            NowPlaying songB{L"C:\\Music\\b.flac", L"Seven Goblins", L"Masayoshi Takanaka", 42.0, 192.0, 2, 0.7f};
            dv.SetNowPlaying(songB);
            RenderPixels(dv);
            Action a;
            RECT dvDjBtn = dv.dj_btn_rect();
            CHECK(dv.Click((dvDjBtn.left + dvDjBtn.right) / 2, (dvDjBtn.top + dvDjBtn.bottom) / 2, &a));
            CHECK(dv.page() == View::Page::Dj);

            // Top Bar search/avatar stay visible; controls sit inside main_rect without overlap
            RenderPixels(dv);
            CHECK(!IsRectEmpty(&dv.search_rect()));
            CHECK(!IsRectEmpty(&dv.avatar_rect()));
            RECT back = dv.dj_back_rect();
            RECT nxt = dv.dj_next_rect();
            RECT off = dv.dj_off_rect();
            RECT mr = dv.main_rect();
            CHECK(!IsRectEmpty(&back) && !IsRectEmpty(&nxt) && !IsRectEmpty(&off));
            CHECK(back.top >= dv.top_bar_rect().top && back.bottom <= dv.top_bar_rect().bottom);
            CHECK(nxt.left >= mr.left && nxt.right <= mr.right && nxt.top >= mr.top && nxt.bottom <= mr.bottom);
            CHECK(off.left >= mr.left && off.right <= mr.right && off.top >= mr.top && off.bottom <= mr.bottom);
            RECT overlap{};
            CHECK(!IntersectRect(&overlap, &back, &nxt));
            CHECK(!IntersectRect(&overlap, &back, &off));
            CHECK(!IntersectRect(&overlap, &nxt, &off));

            // Caption text is never drawn on the DJ page
            dv.SetDj({true, true, 1.4, 0.65, L"", 0.0, true});
            std::vector<uint32_t> noCapPx = RenderPixels(dv);
            dv.SetDj({true, true, 1.4, 0.65,
                      L"This long DJ sentence must never appear anywhere on the redesigned DJ page.", 12.0, true});
            std::vector<uint32_t> withCapPx = RenderPixels(dv);
            CHECK(noCapPx == withCapPx);

            // Idle and speaking art borders do not pulse or flicker with clock or level changes
            dv.SetDj({true, false, 0.4, 0.1, L"", 0.0, true});
            std::vector<uint32_t> idle1 = RenderPixels(dv);
            dv.SetDj({true, false, 2.7, 0.9, L"", 0.0, true});
            std::vector<uint32_t> idle2 = RenderPixels(dv);
            CHECK(idle1 == idle2);

            dv.SetDj({true, true, 1.1, 0.12, L"", 0.0, true});
            std::vector<uint32_t> lowLvl = RenderPixels(dv);
            dv.SetDj({true, true, 1.1, 0.96, L"", 0.0, true});
            std::vector<uint32_t> highLvl = RenderPixels(dv);
            CHECK(lowLvl == highLvl);
            // Steady Ember frame differs cleanly between idle and speaking
            int borderDiff = 0;
            int artCx = (mr.left + mr.right) / 2;
            for (int py = mr.top + 80; py < nxt.top - 50; ++py) {
                for (int px = artCx - 175; px <= artCx + 175; ++px) {
                    if (idle1[(size_t)py * W + px] != highLvl[(size_t)py * W + px])
                        ++borderDiff;
                }
            }
            CHECK(borderDiff > 100);

            // Off state dims the cover art slightly
            dv.SetDj({true, false, 1.0, 0.0, L"", 0.0, true});
            std::vector<uint32_t> onArtPx = RenderPixels(dv);
            dv.SetDj({false, false, 1.0, 0.0, L"", 0.0, false});
            std::vector<uint32_t> offArtPx = RenderPixels(dv);
            int artCy = (mr.top + 80 + nxt.top) / 2 - 40;
            int onLuma = luma(onArtPx[(size_t)artCy * W + artCx]);
            int offLuma = luma(offArtPx[(size_t)artCy * W + artCx]);
            CHECK(offLuma < onLuma);

            // Real album cover PNG rendered via Scaled()/Blit()
            std::wstring djCoverPath = folder + L"\\dj_test_cover.png";
            {
                Gdiplus::Bitmap bmp(64, 64, PixelFormat32bppARGB);
                Gdiplus::Graphics cg(&bmp);
                cg.Clear(Gdiplus::Color(255, 42, 132, 148));
                Gdiplus::SolidBrush warm(Gdiplus::Color(255, 224, 118, 86));
                cg.FillRectangle(&warm, 16, 16, 32, 32);
                CLSID png{};
                UINT cnt = 0, sz = 0;
                Gdiplus::GetImageEncodersSize(&cnt, &sz);
                std::string buf(sz, '\0');
                auto* enc = reinterpret_cast<Gdiplus::ImageCodecInfo*>(&buf[0]);
                Gdiplus::GetImageEncoders(cnt, sz, enc);
                for (UINT i = 0; i < cnt; ++i)
                    if (wcscmp(enc[i].MimeType, L"image/png") == 0)
                        png = enc[i].Clsid;
                CHECK(bmp.Save(djCoverPath.c_str(), &png, nullptr) == Gdiplus::Ok);
            }
            dv.library.lists[0].tracks[0].art = djCoverPath;
            dv.SetDj({true, false, 1.0, 0.0, L"", 0.0, true});
            dv.SetNowPlaying(songA);
            Render(dv, folder + L"\\dj_screen_real_art.png");

            // Full-bleed background uses the current song's cover-family colour and animates smoothly when enabled
            std::vector<uint32_t> bgA = RenderPixels(dv);
            dv.SetNowPlaying(songB);
            std::vector<uint32_t> bgB = RenderPixels(dv);
            int bgX = mr.right - 48, bgY = mr.top + 24;
            uint32_t pxA = bgA[(size_t)bgY * W + bgX];
            uint32_t pxB = bgB[(size_t)bgY * W + bgX];
            CHECK(pxA != pxB);
            CHECK(chan(pxA, 16) > chan(pxB, 16));  // Sexy Eyes (Rose clay) has more red than Seven Goblins (Dusk violet)
            CHECK(chan(pxB, 0) > chan(pxA, 0));    // Seven Goblins (Dusk violet) has more blue than Sexy Eyes

            static ULONGLONG fakeDjClock = 20000;
            View::clock = [] { return fakeDjClock; };
            View::animations_enabled = true;
            View animDj;
            CHECK(ParseHome(kHome, animDj.library));
            animDj.SetNowPlaying(songA);
            RenderPixels(animDj);
            RECT animBtn = animDj.dj_btn_rect();
            CHECK(animDj.Click((animBtn.left + animBtn.right) / 2, (animBtn.top + animBtn.bottom) / 2, &a));
            CHECK(animDj.Advance() && animDj.Animating());
            fakeDjClock += kPageAnimMs + 20;
            CHECK(animDj.Advance());
            RenderPixels(animDj);  // finish page-in transition on songA
            CHECK(!animDj.Animating());

            animDj.SetNowPlaying(songB);
            CHECK(animDj.Advance() && animDj.Animating());
            fakeDjClock += kDjBgAnimMs / 4;
            std::vector<uint32_t> bgMid = RenderPixels(animDj);
            uint32_t pxMid = bgMid[(size_t)bgY * W + bgX];
            CHECK(chan(pxMid, 16) < chan(pxA, 16) && chan(pxMid, 16) > chan(pxB, 16));
            CHECK(chan(pxMid, 0) > chan(pxA, 0) && chan(pxMid, 0) < chan(pxB, 0));
            fakeDjClock += kDjBgAnimMs;
            CHECK(animDj.Advance() && !animDj.Animating());
            CHECK(!animDj.Advance());
            std::vector<uint32_t> bgDone = RenderPixels(animDj);
            CHECK(bgDone[(size_t)bgY * W + bgX] == pxB);

            View::animations_enabled = false;
            animDj.SetNowPlaying(songA);
            CHECK(!animDj.Advance() && !animDj.Animating());
            std::vector<uint32_t> bgSnap = RenderPixels(animDj);
            CHECK(bgSnap[(size_t)bgY * W + bgX] == pxA);
            View::clock = [] { return GetTickCount64(); };

            // Measure steady-state DJ speaking repaint latency (30fps loop simulation)
            dv.SetNowPlaying(songB);
            dv.SetDj({true, true, 1.0, 0.5, L"Speech", 1.0, true});
            RenderPixels(dv);
            RenderPixels(dv);
            LARGE_INTEGER freq{}, tStart{}, tEnd{};
            QueryPerformanceFrequency(&freq);
            HDC screen = GetDC(nullptr);
            HDC memDc = CreateCompatibleDC(screen);
            BITMAPINFO info{};
            info.bmiHeader = {sizeof(BITMAPINFOHEADER), W, -H, 1, 32, BI_RGB};
            void* bits = nullptr;
            HBITMAP bmp = CreateDIBSection(memDc, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
            HGDIOBJ old = SelectObject(memDc, bmp);
            QueryPerformanceCounter(&tStart);
            for (int f = 0; f < 30; ++f) {
                dv.SetDj({true, true, 1.0 + f * 0.033, 0.2 + 0.7 * ((f % 10) / 9.0), L"Speech", 1.0 + f * 0.033, true});
                dv.Paint(memDc, W, H);
            }
            QueryPerformanceCounter(&tEnd);
            SelectObject(memDc, old);
            DeleteObject(bmp);
            DeleteDC(memDc);
            ReleaseDC(nullptr, screen);
            double msPerFrame = (double)(tEnd.QuadPart - tStart.QuadPart) * 1000.0 / (double)freq.QuadPart / 30.0;
            printf("dj_speaking_paint_ms=%.2f\n", msPerFrame);
        }

        // Narrow window (< 1000) and compact window (640x520): main stays full width, controls fit without overlap
        View narrow;
        CHECK(ParseHome(kHome, narrow.library));
        Render(narrow, folder + L"\\dj_narrow_home.png", 900, H);
        CHECK(narrow.main_rect().right == 900 - 8);
        RECT narrowBtn = narrow.dj_btn_rect();
        CHECK(!IsRectEmpty(&narrowBtn));
        Action narrowAct;
        CHECK(narrow.Click((narrowBtn.left + narrowBtn.right) / 2, (narrowBtn.top + narrowBtn.bottom) / 2, &narrowAct));
        CHECK(narrowAct.type == Action::ActivateDj);
        CHECK(narrow.page() == View::Page::Dj && narrow.dj().enabled);
        narrow.SetNowPlaying(initNp);
        Render(narrow, folder + L"\\dj_narrow.png", 900, H);
        CHECK(narrow.main_rect().right == 900 - 8);
        {
            RECT nmr = narrow.main_rect(), ntb = narrow.top_bar_rect();
            RECT nb = narrow.dj_back_rect(), nn = narrow.dj_next_rect(), no = narrow.dj_off_rect();
            RECT ov{};
            CHECK(!IsRectEmpty(&nb) && !IsRectEmpty(&nn) && !IsRectEmpty(&no));
            CHECK(nb.left >= ntb.left && nb.right <= ntb.right && nb.top >= ntb.top && nb.bottom <= ntb.bottom);
            CHECK(nn.left >= nmr.left && nn.right <= nmr.right && nn.top >= nmr.top && nn.bottom <= nmr.bottom);
            CHECK(no.left >= nmr.left && no.right <= nmr.right && no.top >= nmr.top && no.bottom <= nmr.bottom);
            CHECK(!IntersectRect(&ov, &nb, &nn) && !IntersectRect(&ov, &nb, &no) && !IntersectRect(&ov, &nn, &no));
        }
        Render(narrow, folder + L"\\dj_compact.png", 640, 520);
        {
            RECT cmr = narrow.main_rect(), ctb = narrow.top_bar_rect();
            RECT cb = narrow.dj_back_rect(), cn = narrow.dj_next_rect(), co = narrow.dj_off_rect();
            RECT ov{};
            CHECK(!IsRectEmpty(&cb) && !IsRectEmpty(&cn) && !IsRectEmpty(&co));
            CHECK(cb.left >= ctb.left && cb.right <= ctb.right && cb.top >= ctb.top && cb.bottom <= ctb.bottom);
            CHECK(cn.left >= cmr.left && cn.right <= cmr.right && cn.top >= cmr.top && cn.bottom <= cmr.bottom);
            CHECK(co.left >= cmr.left && co.right <= cmr.right && co.top >= cmr.top && co.bottom <= cmr.bottom);
            CHECK(!IntersectRect(&ov, &cb, &cn) && !IntersectRect(&ov, &cb, &co) && !IntersectRect(&ov, &cn, &co));
        }
        CHECK(narrow.SetDj({true, true, 2.5, 0.7, L"Narrow active.", 2.0}));
        CHECK(narrow.dj().clock == 2.5);
    }

    // Selection vs play, page-change clearing, context menu, submenu, edge clipping, likes, and search scope
    {
        // Likes persistence round-trip & likes.jsonl formatting
        std::vector<std::wstring> likesSrc = {
            L"C:\\Music\\a.flac",
            L"C:\\Music\\\x83CA\x6C60.flac",
            L"C:\\Music\\a.flac",
        };
        std::wstring likesPath = folder + L"\\likes.txt";
        CHECK(SaveLikesFile(likesPath, likesSrc));
        CHECK(GetFileAttributesW((likesPath + L".tmp").c_str()) == INVALID_FILE_ATTRIBUTES);
        std::vector<std::wstring> likesLoaded;
        CHECK(LoadLikesFile(likesPath, likesLoaded));
        CHECK(likesLoaded.size() == 2);
        CHECK(likesLoaded[0] == L"C:\\Music\\a.flac");
        CHECK(likesLoaded[1] == L"C:\\Music\\\x83CA\x6C60.flac");

        std::string ev5 = FormatLikeEvent(L"C:\\My \"Music\"\\a.flac", 5, 1700000123LL);
        CHECK(ev5 == "{\"path\":\"C:\\\\My \\\"Music\\\"\\\\a.flac\",\"rating\":5,\"at\":1700000123}\n");
        std::wstring jsonlPath = folder + L"\\likes.jsonl";
        DeleteFileW(jsonlPath.c_str());
        CHECK(AppendLikeEventFile(jsonlPath, L"C:\\Music\\a.flac", 5, 100));
        CHECK(AppendLikeEventFile(jsonlPath, L"C:\\Music\\a.flac", 0, 101));
        std::string jsonlBytes = ReadFileBytes(jsonlPath);
        CHECK(jsonlBytes.find("\"rating\":5,\"at\":100") != std::string::npos);
        CHECK(jsonlBytes.find("\"rating\":0,\"at\":101") != std::string::npos);

        // Search scope: when Your songs (kind=library) exists, Search only searches inside Your songs
        View sv;
        CHECK(ParseHome(kHome, sv.library));
        sv.library.lists.push_back({L"My Playlist 1", L"user", {sv.library.lists[0].tracks[1]}});
        sv.library.lists.push_back({L"Your songs", L"library", {sv.library.lists[0].tracks[0]}});  // only Sexy Eyes
        Render(sv, folder + L"\\scope_home.png");
        sv.SetQuery(L"takanaka");  // Seven Goblins is in On Repeat & My Playlist 1, NOT in Your songs
        Render(sv, folder + L"\\scope_miss.png");
        Action miss;
        CHECK(!sv.DoubleClick(500, 220, &miss));
        sv.SetQuery(L"sexy");
        Render(sv, folder + L"\\scope_hit.png");
        int hitRowY = -1;
        for (int y = 150; y < 380 && hitRowY < 0; y += 4) {
            View probe = sv;
            Action a;
            if (probe.Click(500, y, &a) && probe.selected_track() >= 0)
                hitRowY = y;
        }
        CHECK(hitRowY > 0);
        if (hitRowY > 0) {
            Action hitPlay;
            CHECK(sv.DoubleClick(500, hitRowY, &hitPlay));
            CHECK(hitPlay.type == Action::PlayTrack);
            CHECK(sv.library.lists[hitPlay.list].kind == L"library");
            CHECK(sv.library.lists[hitPlay.list].tracks[hitPlay.track].title == L"Sexy Eyes");
        }

        // Selection clears when page changes, Play buttons/tiles/cards still work on single click
        sv.SetQuery(L"");
        Action homeAct;
        RECT svHome = sv.home_btn_rect();
        CHECK(sv.Click((svHome.left + svHome.right) / 2, (svHome.top + svHome.bottom) / 2, &homeAct));
        CHECK(sv.page() == View::Page::Home);
        CHECK(sv.selected_track() == -1);
        Render(sv, folder + L"\\scope_home2.png");
        sv.MouseMove(500, 400);
        sv.Wheel(-900);
        Render(sv, folder + L"\\scope_home_scrolled.png");
        // Clicking Recently played track card on Home still plays on single click
        Action cardPlay;
        bool cardClicked = false;
        for (int y = 300; y < H && !cardClicked; y += 8) {
            for (int x = sv.main_rect().left + 20; x < sv.main_rect().right - 20 && !cardClicked; x += 12) {
                View probe = sv;
                Action a;
                probe.Click(x, y, &a);
                if (a.type == Action::PlayTrack) {
                    cardPlay = a;
                    cardClicked = true;
                }
            }
        }
        CHECK(cardClicked);

        // Context menu, submenu, edge clipping, all menu actions, and Liked Songs page
        View mv;
        CHECK(ParseHome(kHome, mv.library));
        mv.library.lists.push_back({L"Your songs", L"library", mv.library.lists[0].tracks});
        mv.library.lists.push_back({L"Night Drive", L"user", {mv.library.lists[0].tracks[0]}});
        mv.library.lists.push_back({L"Ambient Focus", L"user", {}});
        mv.SetLikes({mv.library.lists[0].tracks[1].path});
        Render(mv, folder + L"\\mv_home.png");

        // Open Your songs via Your Library
        Action navAct;
        RECT mvSongs = mv.library_songs_rect();
        CHECK(!IsRectEmpty(&mvSongs));
        CHECK(mv.Click((mvSongs.left + mvSongs.right) / 2, (mvSongs.top + mvSongs.bottom) / 2, &navAct));
        CHECK(mv.page() == View::Page::Playlist);
        Render(mv, folder + L"\\menu_base.png");

        // Find row 0 Y and row 1 Y
        int row0 = -1, row1 = -1;
        for (int y = 340; y < H; y += 4) {
            View probe = mv;
            Action a;
            if (probe.Click(400, y, &a) && probe.selected_track() == 0 && row0 < 0)
                row0 = y;
            if (probe.Click(400, y, &a) && probe.selected_track() == 1 && row1 < 0)
                row1 = y;
        }
        CHECK(row0 > 0 && row1 > row0);

        // Single click selects row 1, Enter plays it, double-click on '+' does not trigger PlayTrack
        CHECK(mv.Click(400, row1, &navAct));
        CHECK(navAct.type == Action::None);
        CHECK(mv.selected_track() == 1);
        Action entAct;
        mv.KeyDown(VK_RETURN, &entAct);
        CHECK(entAct.type == Action::PlayTrack);
        CHECK(entAct.track == 1);
        int plusX = mv.main_rect().right - 24 - 26;
        Action dblPlus;
        CHECK(!mv.DoubleClick(plusX, row0 + 24, &dblPlus));
        CHECK(dblPlus.type == Action::None);

        // Right-clicking outside a song row does nothing
        CHECK(!mv.RightClick(60, 40));
        CHECK(!mv.menu_open());

        // Right-click row 0 -> opens L3 context menu and selects row 0
        CHECK(mv.RightClick(420, row0));
        CHECK(mv.menu_open());
        CHECK(mv.selected_track() == 0);
        mv.MouseMove(mv.menu_rect().left + 40, mv.menu_rect().top + 20);
        Render(mv, folder + L"\\context_menu.png");

        // Close on Esc, Wheel, and outside click
        Action escAct;
        CHECK(mv.KeyDown(VK_ESCAPE, &escAct));
        CHECK(!mv.menu_open());
        CHECK(mv.RightClick(420, row0));
        CHECK(mv.menu_open());
        CHECK(mv.Wheel(-120));
        CHECK(!mv.menu_open());
        CHECK(mv.RightClick(420, row0));
        CHECK(mv.menu_open());
        Action outsideAct;
        CHECK(mv.Click(40, 40, &outsideAct));
        CHECK(outsideAct.type == Action::None);
        CHECK(!mv.menu_open());

        // Edge clipping: right-click near bottom-right of window (900x600)
        Render(mv, folder + L"\\context_pre_edge.png", 900, 600);
        mv.MouseMove(450, 300);
        mv.Wheel(-300);
        Render(mv, folder + L"\\context_pre_edge.png", 900, 600);
        int edgeRowY = -1;
        for (int y = 300; y < 600; y += 4) {
            View probe = mv;
            Action a;
            if (probe.Click(400, y, &a) && probe.selected_track() == 2) {
                edgeRowY = y;
                break;
            }
        }
        CHECK(edgeRowY > 0);
        if (edgeRowY > 0) {
            CHECK(mv.RightClick(860, edgeRowY + 4));
            CHECK(mv.menu_open());
            RECT mr = mv.menu_rect();
            CHECK(mr.left >= 0 && mr.top >= 0 && mr.right <= 900 && mr.bottom <= 600);
            // Hover "Add to playlist" row (5th item -> y ~ mr.top + 6 + 3*34 + 9 + 34 + 17)
            mv.MouseMove(mr.left + 40, mr.top + 6 + 3 * 34 + 9 + 34 + 17);
            CHECK(mv.submenu_open());
            RECT sr = mv.submenu_rect();
            CHECK(sr.left >= 0 && sr.top >= 0 && sr.right <= 900 && sr.bottom <= 600);
            Render(mv, folder + L"\\context_menu_edge.png", 900, 600);
            mv.KeyDown(VK_ESCAPE, &escAct);
        }
        mv.MouseMove(450, 300);
        mv.Wheel(300);

        // Open menu on row 0 at (420, row0) in 1100x720 and hover "Add to playlist" -> submenu opens & renders
        Render(mv, folder + L"\\context_reset.png");
        CHECK(mv.RightClick(420, row0));
        RECT mr = mv.menu_rect();
        int item0Y = mr.top + 6 + 17;
        int item1Y = item0Y + 34;
        int item2Y = item1Y + 34;
        int item3Y = mr.top + 6 + 3 * 34 + 9 + 17;  // Like/Unlike
        int item4Y = item3Y + 34;                   // Add to playlist
        int item5Y = item4Y + 34;                   // Go to artist
        CHECK(mv.MouseMove(mr.left + 40, item4Y));
        CHECK(mv.submenu_open());
        Render(mv, folder + L"\\context_submenu.png");

        // Submenu actions: add row 0 to Ambient Focus (2nd user list), check no duplicate on Night Drive
        RECT sr = mv.submenu_rect();
        Action subAdd;
        CHECK(mv.Click(sr.left + 40, sr.top + 6 + 34 + 17, &subAdd));
        CHECK(subAdd.type == Action::AddTrack);
        CHECK(!mv.menu_open());
        int ambIdx = -1;
        for (int i = 0; i < (int)mv.library.lists.size(); ++i)
            if (mv.library.lists[i].name == L"Ambient Focus")
                ambIdx = i;
        CHECK(ambIdx >= 0 && mv.library.lists[ambIdx].tracks.size() == 1);

        // Submenu "New playlist" creates playlist with track
        CHECK(mv.RightClick(420, row0));
        mv.MouseMove(mv.menu_rect().left + 40, item4Y);
        CHECK(mv.submenu_open());
        sr = mv.submenu_rect();
        Action subNew;
        CHECK(mv.Click(sr.left + 40, sr.bottom - 6 - 17, &subNew));
        CHECK(subNew.type == Action::AddTrack);
        CHECK(mv.library.lists[subNew.list].kind == L"user");
        CHECK(mv.library.lists[subNew.list].tracks.size() == 1);

        // Play, Add to queue, Play next, Like, Unlike
        Action ma;
        CHECK(mv.RightClick(420, row0));
        CHECK(mv.Click(mr.left + 40, item0Y, &ma));
        CHECK(ma.type == Action::PlayTrack && ma.track == 0);

        CHECK(mv.RightClick(420, row0));
        CHECK(mv.Click(mr.left + 40, item1Y, &ma));
        CHECK(ma.type == Action::AddToQueue && ma.path == mv.library.lists[0].tracks[0].path);

        // Q queues the song under the mouse, or else the selected one
        View quick = mv;
        quick.MouseMove(420, row0);
        CHECK(quick.QueueSong(&ma) && ma.type == Action::AddToQueue && ma.path == mv.library.lists[0].tracks[0].path);
        quick.MouseMove(-1, -1);
        CHECK(quick.QueueSong(&ma) && ma.path == mv.library.lists[0].tracks[0].path);

        // A queued song, and only that one, shows a Q before its album
        {
            View waiting = mv;
            waiting.SetQueue(L"", {}, {});
            RenderPixels(waiting);
            CHECK(waiting.queued_mark_rects().empty());
            waiting.MouseMove(420, row0);
            CHECK(waiting.QueueSong(&ma));
            RenderPixels(waiting);
            CHECK(waiting.queued_mark_rects().size() == 1);
            if (waiting.queued_mark_rects().size() == 1) {
                const RECT mark = waiting.queued_mark_rects()[0];
                CHECK(std::abs((mark.top + mark.bottom) / 2 - row0) < 28);  // on the queued song's row
            }
        }

        CHECK(mv.RightClick(420, row0));
        CHECK(mv.Click(mr.left + 40, item2Y, &ma));
        CHECK(ma.type == Action::PlayNext && ma.path == mv.library.lists[0].tracks[0].path);

        CHECK(!mv.IsLiked(mv.library.lists[0].tracks[0].path));
        CHECK(mv.RightClick(420, row0));
        CHECK(mv.Click(mr.left + 40, item3Y, &ma));
        CHECK(ma.type == Action::LikeTrack);
        CHECK(mv.IsLiked(mv.library.lists[0].tracks[0].path));

        // Clicking Like again unlikes it
        CHECK(mv.RightClick(420, row0));
        CHECK(mv.Click(mr.left + 40, item3Y, &ma));
        CHECK(ma.type == Action::UnlikeTrack);
        CHECK(!mv.IsLiked(mv.library.lists[0].tracks[0].path));

        // Like row 0 and row 2 so Liked Songs page has multiple songs, then open Liked Songs in Your Library
        CHECK(mv.RightClick(420, row0));
        CHECK(mv.Click(mr.left + 40, item3Y, &ma));
        CHECK(mv.RightClick(420, row1 + 56));
        CHECK(mv.Click(mv.menu_rect().left + 40, mv.menu_rect().top + 6 + 3 * 34 + 9 + 17, &ma));
        RECT mvLiked = mv.library_liked_rect();
        CHECK(!IsRectEmpty(&mvLiked));
        CHECK(mv.Click((mvLiked.left + mvLiked.right) / 2, (mvLiked.top + mvLiked.bottom) / 2, &ma));
        CHECK(mv.page() == View::Page::Liked);
        CHECK(mv.selected_track() == -1);
        Render(mv, folder + L"\\liked_page.png");

        // Liked page Play button works
        {
            RECT lpPlay = mv.playlist_play_rect();
            CHECK(!IsRectEmpty(&lpPlay));
            View probe = mv;
            Action pa;
            probe.Click((lpPlay.left + lpPlay.right) / 2, (lpPlay.top + lpPlay.bottom) / 2, &pa);
            CHECK(pa.type == Action::PlayList && pa.list == View::kLikedList);
        }

        // Go to artist from context menu opens the Artist page for Masayoshi Takanaka
        CHECK(mv.RightClick(420, row0));
        Action artistAct;
        CHECK(mv.Click(mv.menu_rect().left + 40, mv.menu_rect().top + 6 + 3 * 34 + 9 + 2 * 34 + 17, &artistAct));
        CHECK(mv.page() == View::Page::Artist);
        CHECK(mv.current_artist() == L"Masayoshi Takanaka");

        // Remove from this playlist appears on user playlists and removes the track
        RECT ndRow{};
        for (const RECT& rr : mv.library_row_rects()) {
            View probe = mv;
            Action pa;
            if (probe.Click((rr.left + rr.right) / 2, (rr.top + rr.bottom) / 2, &pa) &&
                probe.page() == View::Page::Playlist && probe.current_list() >= 0 &&
                probe.library.lists[probe.current_list()].name == L"Night Drive") {
                ndRow = rr;
                break;
            }
        }
        CHECK(!IsRectEmpty(&ndRow));
        CHECK(mv.Click((ndRow.left + ndRow.right) / 2, (ndRow.top + ndRow.bottom) / 2, &ma));  // Night Drive
        CHECK(mv.page() == View::Page::Playlist);
        CHECK(mv.library.lists[mv.current_list()].name == L"Night Drive");
        Render(mv, folder + L"\\user_playlist_before_remove.png");
        int ndRow0 = -1;
        for (int y = 340; y < H; y += 4) {
            View probe = mv;
            Action a;
            if (probe.Click(400, y, &a) && probe.selected_track() == 0) {
                ndRow0 = y;
                break;
            }
        }
        CHECK(ndRow0 > 0);
        if (ndRow0 > 0) {
            CHECK(mv.RightClick(420, ndRow0));
            RECT umr = mv.menu_rect();
            Render(mv, folder + L"\\context_menu_user_playlist.png");
            Action remAct;
            CHECK(mv.Click(umr.left + 40, umr.bottom - 6 - 17, &remAct));
            CHECK(remAct.type == Action::RemoveTrack);
            CHECK(mv.library.lists[mv.current_list()].tracks.empty());
        }
    }

    // Now-playing bar: layout, controls hit-testing, slider math/dragging, live change detection, art lookup, ellipsizing, states
    {
        // SliderFraction edge math
        RECT tr{100, 10, 300, 30};
        CHECK(SliderFraction(50, tr) == 0.0);
        CHECK(SliderFraction(100, tr) == 0.0);
        CHECK(std::fabs(SliderFraction(200, tr) - 0.5) < 1e-9);
        CHECK(SliderFraction(300, tr) == 1.0);
        CHECK(SliderFraction(350, tr) == 1.0);
        CHECK(SliderFraction(100, RECT{100, 10, 100, 30}) == 0.0);

        View npv;
        CHECK(ParseHome(kHome, npv.library));

        // Nothing playing state
        NowPlaying emptyNp;
        emptyNp.volume = 0.65f;
        CHECK(npv.SetNowPlaying(emptyNp));
        CHECK(!npv.SetNowPlaying(emptyNp));
        Render(npv, folder + L"\\now_empty.png");

        CHECK(npv.now_bar_rect().left == 8 && npv.now_bar_rect().right == W - 8);
        CHECK(npv.now_bar_rect().bottom == H - 8 && npv.now_bar_rect().bottom - npv.now_bar_rect().top == 80);
        CHECK(npv.main_rect().bottom == npv.now_bar_rect().top - 8);
        CHECK(npv.main_rect().right == W - 8);

        // Wheel over now-playing bar does not scroll main area
        npv.MouseMove(npv.now_bar_rect().left + 120, npv.now_bar_rect().top + 40);
        CHECK(!npv.Wheel(-240));

        // Seek disabled when nothing playing, volume & play button still work
        Action a;
        int seekMidX = (npv.seek_rect().left + npv.seek_rect().right) / 2;
        int seekMidY = (npv.seek_rect().top + npv.seek_rect().bottom) / 2;
        CHECK(!npv.Click(seekMidX, seekMidY, &a));
        CHECK(a.type == Action::None);
        CHECK(!npv.dragging_seek());

        int playX = (npv.play_rect().left + npv.play_rect().right) / 2;
        int playY = (npv.play_rect().top + npv.play_rect().bottom) / 2;
        npv.Click(playX, playY, &a);
        CHECK(a.type == Action::TogglePlay);

        int volMidX = (npv.volume_rect().left + npv.volume_rect().right) / 2;
        int volMidY = (npv.volume_rect().top + npv.volume_rect().bottom) / 2;
        CHECK(npv.Click(volMidX, volMidY, &a));
        CHECK(a.type == Action::SetVolume);
        CHECK(std::fabs(a.volume - 0.5f) < 0.02f);
        CHECK(npv.dragging_volume());
        CHECK(npv.MouseUp(volMidX, volMidY, &a));
        CHECK(!npv.dragging_volume());

        // Empty-state SetNowPlaying detects shuffle/repeat transitions even when nothing is playing
        CHECK(!npv.now_playing().shuffle && !npv.now_playing().repeat);
        emptyNp.shuffle = true;
        CHECK(npv.SetNowPlaying(emptyNp));
        CHECK(!npv.SetNowPlaying(emptyNp));
        emptyNp.repeat = true;
        CHECK(npv.SetNowPlaying(emptyNp));
        emptyNp.shuffle = false;
        emptyNp.repeat = false;
        CHECK(npv.SetNowPlaying(emptyNp));

        // Playing state with library track (falls back to gradient cover)
        npv.MouseMove(-1, -1);
        NowPlaying playing{L"C:\\Music\\b.flac", L"Seven Goblins", L"Masayoshi Takanaka", 64.0, 192.0, 2, 0.72f};
        CHECK(npv.SetNowPlaying(playing));
        CHECK(!npv.SetNowPlaying(playing));
        Render(npv, folder + L"\\now_playing.png");
        Render(npv, folder + L"\\now_shuffle_off.png");

        // Layout and hit testing for shuffle (left of prev) and repeat (right of next)
        RECT shufRc = npv.shuffle_rect();
        RECT prevRc = npv.prev_rect();
        RECT playRc = npv.play_rect();
        RECT nextRc = npv.next_rect();
        RECT repRc = npv.repeat_rect();
        CHECK(!IsRectEmpty(&shufRc));
        CHECK(!IsRectEmpty(&repRc));
        CHECK(shufRc.right < prevRc.left);
        CHECK(prevRc.right < playRc.left);
        CHECK(playRc.right < nextRc.left);
        CHECK(nextRc.right < repRc.left);
        CHECK(shufRc.top >= npv.now_bar_rect().top && shufRc.bottom <= npv.seek_rect().top);
        CHECK(repRc.top >= npv.now_bar_rect().top && repRc.bottom <= npv.seek_rect().top);

        int shufX = (shufRc.left + shufRc.right) / 2;
        int shufY = (shufRc.top + shufRc.bottom) / 2;
        int repX = (repRc.left + repRc.right) / 2;
        int repY = (repRc.top + repRc.bottom) / 2;
        CHECK(npv.MouseMove(shufX, shufY));
        CHECK(npv.MouseMove(-1, -1));
        CHECK(npv.Click(shufX, shufY, &a));
        CHECK(a.type == Action::ToggleShuffle && npv.now_playing().shuffle &&
              npv.shuffle_mode() == ShuffleMode::On);
        Render(npv, folder + L"\\now_shuffle_on.png");
        CHECK(npv.Click(shufX, shufY, &a));
        CHECK(a.type == Action::ToggleShuffle && npv.now_playing().shuffle &&
              npv.shuffle_mode() == ShuffleMode::Smart);
        Render(npv, folder + L"\\now_shuffle_smart.png");
        CHECK(npv.Click(shufX, shufY, &a));
        CHECK(a.type == Action::ToggleShuffle && !npv.now_playing().shuffle &&
              npv.shuffle_mode() == ShuffleMode::Off);
        CHECK(npv.DoubleClick(shufX, shufY, &a));
        CHECK(a.type == Action::ToggleShuffle && npv.now_playing().shuffle &&
              npv.shuffle_mode() == ShuffleMode::On);
        CHECK(npv.DoubleClick(shufX, shufY, &a));
        CHECK(a.type == Action::ToggleShuffle && npv.now_playing().shuffle &&
              npv.shuffle_mode() == ShuffleMode::Smart);
        CHECK(npv.DoubleClick(shufX, shufY, &a));
        CHECK(a.type == Action::ToggleShuffle && !npv.now_playing().shuffle &&
              npv.shuffle_mode() == ShuffleMode::Off);

        CHECK(npv.MouseMove(repX, repY));
        CHECK(npv.MouseMove(-1, -1));
        CHECK(npv.Click(repX, repY, &a));
        CHECK(a.type == Action::ToggleRepeat && npv.now_playing().repeat);
        Render(npv, folder + L"\\now_repeat_on.png");
        CHECK(npv.Click(repX, repY, &a));
        CHECK(a.type == Action::ToggleRepeat && npv.now_playing().repeat && npv.now_playing().repeatOne);
        Render(npv, folder + L"\\now_repeat_one.png");
        CHECK(npv.Click(repX, repY, &a));
        CHECK(a.type == Action::ToggleRepeat && !npv.now_playing().repeat && !npv.now_playing().repeatOne);
        CHECK(npv.DoubleClick(repX, repY, &a));
        CHECK(a.type == Action::ToggleRepeat && npv.now_playing().repeat && !npv.now_playing().repeatOne);
        CHECK(npv.DoubleClick(repX, repY, &a));
        CHECK(a.type == Action::ToggleRepeat && npv.now_playing().repeatOne);
        CHECK(npv.DoubleClick(repX, repY, &a));
        CHECK(a.type == Action::ToggleRepeat && !npv.now_playing().repeat);

        // Hit testing each control
        int prevX = (npv.prev_rect().left + npv.prev_rect().right) / 2;
        int prevY = (npv.prev_rect().top + npv.prev_rect().bottom) / 2;
        int nextX = (npv.next_rect().left + npv.next_rect().right) / 2;
        int nextY = (npv.next_rect().top + npv.next_rect().bottom) / 2;
        npv.Click(prevX, prevY, &a);
        CHECK(a.type == Action::Previous);
        npv.DoubleClick(prevX, prevY, &a);
        CHECK(a.type == Action::Previous);

        npv.Click(playX, playY, &a);
        CHECK(a.type == Action::TogglePlay);
        npv.DoubleClick(playX, playY, &a);
        CHECK(a.type == Action::TogglePlay);

        npv.Click(nextX, nextY, &a);
        CHECK(a.type == Action::Next);
        npv.DoubleClick(nextX, nextY, &a);
        CHECK(a.type == Action::Next);

        // Clicking empty space in now-playing bar does nothing
        CHECK(!npv.Click(npv.now_bar_rect().left + 30, npv.now_bar_rect().top + 40, &a));
        CHECK(a.type == Action::None);

        // Live update change detection
        NowPlaying probe = playing;
        probe.position = 64.02;  // same second and same pixel
        CHECK(!npv.SetNowPlaying(probe));
        probe.position = 65.05;  // crosses second boundary
        CHECK(npv.SetNowPlaying(probe));
        probe.state = 1;  // paused
        CHECK(npv.SetNowPlaying(probe));
        npv.MouseMove(-1, -1);
        Render(npv, folder + L"\\now_paused.png");
        probe.state = 2;
        CHECK(npv.SetNowPlaying(probe));
        probe.title = L"Seven Goblins (Live)";
        CHECK(npv.SetNowPlaying(probe));
        probe.artist = L"Takanaka";
        CHECK(npv.SetNowPlaying(probe));
        probe.duration = 210.0;
        CHECK(npv.SetNowPlaying(probe));
        probe.volume = 0.7202f;  // sub-pixel noise
        CHECK(!npv.SetNowPlaying(probe));
        probe.volume = 0.35f;
        CHECK(npv.SetNowPlaying(probe));
        probe.shuffle = true;
        CHECK(npv.SetNowPlaying(probe));
        CHECK(!npv.SetNowPlaying(probe));
        probe.repeat = true;
        CHECK(npv.SetNowPlaying(probe));
        CHECK(!npv.SetNowPlaying(probe));

        // Sub-second pixel change on a short track
        NowPlaying shortTrack{L"C:\\Music\\s.flac", L"Short", L"A", 10.0, 20.0, 2, 0.5f};
        CHECK(npv.SetNowPlaying(shortTrack));
        shortTrack.position = 10.6;  // same integer second (10), multiple pixels moved
        CHECK(npv.SetNowPlaying(shortTrack));

        // Clamping invalid/NaN values
        NowPlaying weird{L"C:\\Music\\w.flac", L"Weird", L"A", 500.0, 100.0, 99, 2.5f};
        CHECK(npv.SetNowPlaying(weird));
        CHECK(npv.now_playing().state == 0);
        CHECK(npv.now_playing().position == 100.0);
        CHECK(npv.now_playing().volume == 1.0f);

        // Dragging seek bar (clamped at left/right edges, resists background SetNowPlaying)
        CHECK(npv.SetNowPlaying(playing));
        Render(npv, folder + L"\\now_pre_drag.png");
        RECT sr = npv.seek_rect();
        CHECK(npv.Click((sr.left + sr.right) / 2, (sr.top + sr.bottom) / 2, &a));
        CHECK(a.type == Action::Seek);
        CHECK(npv.dragging_seek());
        CHECK(std::fabs(a.position - 96.0) < 2.0);

        CHECK(npv.MouseMove(sr.left - 40, (sr.top + sr.bottom) / 2, &a));
        CHECK(a.type == Action::Seek && a.position == 0.0);
        CHECK(npv.MouseMove(sr.right + 40, (sr.top + sr.bottom) / 2, &a));
        CHECK(a.type == Action::Seek && a.position == 192.0);

        int dragTargetX = sr.left + (sr.right - sr.left) * 3 / 4;
        CHECK(npv.MouseMove(dragTargetX, (sr.top + sr.bottom) / 2, &a));
        double draggedPos = a.position;
        // Background update for same track must not snap dragged position back
        NowPlaying stale = playing;
        stale.position = 10.0;
        npv.SetNowPlaying(stale);
        CHECK(std::fabs(npv.now_playing().position - draggedPos) < 1e-6);
        Render(npv, folder + L"\\now_dragging.png");

        CHECK(npv.MouseUp(dragTargetX, (sr.top + sr.bottom) / 2, &a));
        CHECK(!npv.dragging_seek());
        CHECK(a.type == Action::Seek);
        CHECK(std::fabs(a.position - 144.0) < 2.0);

        // Volume drag at edges
        RECT vr = npv.volume_rect();
        CHECK(npv.Click(vr.left, (vr.top + vr.bottom) / 2, &a));
        CHECK(a.type == Action::SetVolume && a.volume == 0.0f);
        CHECK(npv.dragging_volume());
        CHECK(npv.MouseMove(vr.right + 30, (vr.top + vr.bottom) / 2, &a));
        CHECK(a.type == Action::SetVolume && a.volume == 1.0f);
        // Background SetNowPlaying preserves dragged volume
        stale.volume = 0.1f;
        npv.SetNowPlaying(stale);
        CHECK(npv.now_playing().volume == 1.0f);
        CHECK(npv.MouseMove(vr.left - 30, (vr.top + vr.bottom) / 2, &a));
        CHECK(a.type == Action::SetVolume && a.volume == 0.0f);
        CHECK(npv.MouseUp(vr.left + (vr.right - vr.left) / 2, (vr.top + vr.bottom) / 2, &a));
        CHECK(!npv.dragging_volume());
        CHECK(a.type == Action::SetVolume);
        CHECK(std::fabs(a.volume - 0.5f) < 0.02f);

        // Long title & artist that ellipsize + real cover art lookup from library (case-insensitive path)
        std::wstring artPath = folder + L"\\test_cover.png";
        {
            Gdiplus::Bitmap bmp(16, 16, PixelFormat32bppARGB);
            Gdiplus::Graphics bg(&bmp);
            bg.Clear(Gdiplus::Color(255, 76, 143, 154));
            Gdiplus::SolidBrush accent(Gdiplus::Color(255, 232, 118, 92));
            bg.FillRectangle(&accent, 4, 4, 8, 8);
            CLSID png{};
            UINT cnt = 0, sz = 0;
            Gdiplus::GetImageEncodersSize(&cnt, &sz);
            std::string buf(sz, '\0');
            auto* enc = reinterpret_cast<Gdiplus::ImageCodecInfo*>(&buf[0]);
            Gdiplus::GetImageEncoders(cnt, sz, enc);
            for (UINT i = 0; i < cnt; ++i)
                if (wcscmp(enc[i].MimeType, L"image/png") == 0)
                    png = enc[i].Clsid;
            CHECK(bmp.Save(artPath.c_str(), &png, nullptr) == Gdiplus::Ok);
        }
        npv.library.lists[0].tracks[0].art = artPath;
        NowPlaying longNp{
            L"c:\\music\\A.FLAC",
            L"An Extraordinarily Long Track Title That Must Ellipsize Cleanly Without Colliding Into The Center Transport Controls",
            L"A Very Long Collective Artist Name Featuring Several Guests Who Should Also Ellipsize Smoothly",
            125.0,
            248.0,
            2,
            0.40f};
        CHECK(npv.SetNowPlaying(longNp));
        npv.MouseMove(-1, -1);
        Render(npv, folder + L"\\now_long_title.png");
    }

    // Next-song selection, 25s prep trigger, break state machine, WAV parsing, DJ Home tile/card & Next button
    {
        // Next-song selection (including repeat wrap-around)
        std::vector<std::wstring> queue = {L"C:\\Music\\one.flac", L"C:\\Music\\Two.flac", L"C:\\Music\\three.flac"};
        CHECK(FindNextTrackPath(queue, 0, L"C:\\Music\\one.flac") == L"C:\\Music\\Two.flac");
        CHECK(FindNextTrackPath(queue, -1, L"c:\\music\\two.flac") == L"C:\\Music\\three.flac");
        CHECK(FindNextTrackPath(queue, 2, L"C:\\Music\\three.flac").empty());
        CHECK(FindNextTrackPath(queue, 2, L"C:\\Music\\three.flac", true) == L"C:\\Music\\one.flac");
        CHECK(FindNextTrackPath({}, 0, L"C:\\Music\\one.flac").empty());

        // Voice server command: only when both the Python environment and the script exist
        {
            auto both = [](const std::wstring&) { return true; };
            auto none = [](const std::wstring&) { return false; };
            auto scriptOnly = [](const std::wstring& p) { return p.find(L"_server.py") != std::wstring::npos; };
            auto sesameOnly = [](const std::wstring& p) { return p.find(L"sesame") != std::wstring::npos || p.find(L".venv-csm") != std::wstring::npos; };
            auto noVoxcpm = [](const std::wstring& p) { return p.find(L"voxcpm") == std::wstring::npos; };
            std::wstring cmd = VoiceServerCommand(L"C:\\Users\\Me\\midnight\\engine", both);
            CHECK(cmd == L"\"C:\\Users\\Me\\midnight\\engine\\..\\tts-local\\.venv-voxcpm\\Scripts\\python.exe\" \"C:\\Users\\Me\\midnight\\engine\\voxcpm_server.py\"");
            CHECK(VoiceServerCommand(L"C:\\Users\\Me\\midnight\\engine", noVoxcpm) ==
                  L"\"C:\\Users\\Me\\midnight\\engine\\..\\tts-local\\.venv-cb\\Scripts\\python.exe\" \"C:\\Users\\Me\\midnight\\engine\\turbo_server.py\"");
            CHECK(VoiceServerCommand(L"C:\\Users\\Me\\midnight\\engine", sesameOnly) ==
                  L"\"C:\\Users\\Me\\midnight\\engine\\..\\tts-local\\.venv-csm\\Scripts\\python.exe\" \"C:\\Users\\Me\\midnight\\engine\\sesame_server.py\"");
            CHECK(VoiceServerCommand(L"C:\\Users\\Me\\midnight\\engine", none).empty());
            CHECK(VoiceServerCommand(L"C:\\Users\\Me\\midnight\\engine", scriptOnly).empty());
            CHECK(VoiceServerCommand(L"", both).empty());
        }

        // Starting the DJ with an intro already prepared for the first song speaks at once
        {
            DjLine line;
            line.id = 7;
            line.path = L"C:\\Music\\One.flac";
            line.audio = L"C:\\data\\dj_voice.wav";
            bool ready = false;
            CHECK(DjSeenIdOnStart(true, line, L"c:\\music\\one.flac", true, 0, &ready) == 6 && ready);
            CHECK(DjSeenIdOnStart(true, line, L"c:\\music\\one.flac", true, 7, &ready) == 7 && !ready);  // already spoken, not repeated
            CHECK(DjSeenIdOnStart(true, line, L"C:\\Music\\Other.flac", true, 0, &ready) == 7 && !ready);  // another song
            CHECK(DjSeenIdOnStart(true, line, L"C:\\Music\\One.flac", false, 0, &ready) == 7 && !ready);   // audio file missing
            line.audio.clear();
            CHECK(DjSeenIdOnStart(true, line, L"C:\\Music\\One.flac", true, 0, &ready) == 7 && !ready);    // no audio recorded
            CHECK(DjSeenIdOnStart(false, DjLine{}, L"C:\\Music\\One.flac", false, 0, &ready) == 0 && !ready);
            DjLine zero;
            zero.path = L"C:\\Music\\One.flac";
            zero.audio = L"x";
            CHECK(DjSeenIdOnStart(true, zero, L"C:\\Music\\One.flac", true, 0, nullptr) == 0);
        }

        // The DJ only talks right as a song starts
        CHECK(DjMayTalkAt(0.0) && DjMayTalkAt(kDjTalkWindowSeconds));
        CHECK(!DjMayTalkAt(kDjTalkWindowSeconds + 0.1) && !DjMayTalkAt(95.0) && !DjMayTalkAt(-1.0));

        // A ready intro is used at a song's start only for that song, and only with its voice on disk
        {
            DjLine ready;
            ready.id = 7;
            ready.text = L"Up next, Blackbird, by Alter Bridge.";
            ready.path = L"C:\\Music\\Blackbird.flac";
            ready.audio = L"C:\\Data\\dj_cache\\abc.wav";
            CHECK(UseReadyIntro(ready, L"c:\\music\\blackbird.FLAC", true));
            CHECK(!UseReadyIntro(ready, L"C:\\Music\\Redbone.flac", true));
            CHECK(!UseReadyIntro(ready, L"C:\\Music\\Blackbird.flac", false));
            ready.audio.clear();
            CHECK(!UseReadyIntro(ready, L"C:\\Music\\Blackbird.flac", true));
        }

        // Any song with an intro in the engine's stock index is found at once, however fast the skips come
        {
            std::string tsv = "C:\\Music\\a.flac\tC:\\cache\\a.wav\tLine for A. Up next, A.\r\n"
                              "C:\\Music\\Caf\xC3\xA9.flac\tC:\\cache\\c.wav\tCaf\xC3\xA9 line.\n"
                              "broken row without tabs\n";
            DjLine found;
            CHECK(FindReadyIntro(tsv, L"c:\\music\\A.FLAC", found));
            CHECK(found.audio == L"C:\\cache\\a.wav" && found.text == L"Line for A. Up next, A.");
            CHECK(FindReadyIntro(tsv, L"C:\\Music\\Caf\u00e9.flac", found) && found.text == L"Caf\u00e9 line.");
            CHECK(!FindReadyIntro(tsv, L"C:\\Music\\missing.flac", found));
            CHECK(!FindReadyIntro("", L"C:\\Music\\a.flac", found));
        }

        // The next intro is prepared as soon as a song starts (10 minutes before the end at the latest), once per song
        DjPrepTracker prep;
        CHECK(!prep.ShouldPrepare(10.0, 200.0));  // no active track
        prep.OnTrackStart(L"C:\\Music\\one.flac");
        CHECK(!prep.ShouldPrepare(100.0, 0.0));   // unknown duration
        CHECK(!prep.ShouldPrepare(-1.0, 200.0));  // negative position
        CHECK(!prep.ShouldPrepare(std::numeric_limits<double>::quiet_NaN(), 200.0));
        CHECK(prep.ShouldPrepare(0.5, 200.0));    // an ordinary song fires right away, once
        CHECK(!prep.ShouldPrepare(1.0, 200.0));   // does not fire again
        CHECK(!prep.ShouldPrepare(190.0, 200.0));
        // A very long track waits until 10 minutes are left
        prep.OnTrackStart(L"C:\\Music\\long.flac");
        CHECK(!prep.ShouldPrepare(299.9, 900.0));  // 600.1s left
        CHECK(prep.ShouldPrepare(300.0, 900.0));   // 600.0s left -> fires once
        CHECK(!prep.ShouldPrepare(301.0, 900.0));
        // Short track fires once when position updates
        prep.OnTrackStart(L"C:\\Music\\short.flac");
        CHECK(prep.ShouldPrepare(0.5, 18.0));
        CHECK(!prep.ShouldPrepare(5.0, 18.0));
        prep.Reset();
        CHECK(!prep.ShouldPrepare(150.0, 200.0));

        // Break state machine, radio style: the music keeps playing, ducked under the DJ -> WAV -> done -> back up
        DjBreakMachine brk;
        auto ef = brk.BeginBreak(true);
        CHECK(ef.duck && ef.startWav && !ef.pausePlayer && !ef.resumePlayer && !ef.startSapi);
        CHECK(brk.active() && brk.ducked() && !brk.paused_player());
        ef = brk.OnWavResult(true);
        CHECK(!ef.resumePlayer && !ef.startSapi && !ef.unduck);
        ef = brk.Poll(false, false, 0.5, 3.0);
        CHECK(!ef.stopWav && !ef.unduck && brk.active());
        ef = brk.Poll(true, false, 2.5, 3.0);
        CHECK(ef.stopWav && ef.unduck && !ef.resumePlayer && !brk.active() && !brk.ducked());

        // WAV failure -> SAPI fallback stays ducked (no second duck) -> done -> back up
        ef = brk.BeginBreak(true);
        CHECK(ef.duck && ef.startWav);
        ef = brk.OnWavResult(false);
        CHECK(ef.startSapi && !ef.unduck && brk.ducked());
        ef = brk.OnSapiResult(true);
        CHECK(!ef.duck && brk.ducked());
        ef = brk.Poll(false, true, 1.0, 3.0);
        CHECK(ef.unduck && !brk.active());

        // WAV and SAPI both fail -> caption only, the music comes straight back up
        ef = brk.BeginBreak(true);
        brk.OnWavResult(false);
        ef = brk.OnSapiResult(false);
        CHECK(ef.unduck && !brk.ducked() && brk.mode() == DjBreakMachine::Mode::Caption);

        // SAPI-only break ducks when speech starts; SAPI unavailable -> caption-only timeout without ducking
        ef = brk.BeginBreak(false);
        CHECK(!ef.pausePlayer && !ef.duck && ef.startSapi);
        ef = brk.OnSapiResult(false);
        CHECK(!ef.duck && !ef.unduck && brk.mode() == DjBreakMachine::Mode::Caption);
        ef = brk.Poll(false, false, 2.9, 3.0);
        CHECK(brk.active());
        ef = brk.Poll(false, false, 3.0, 3.0);
        CHECK(!brk.active());

        // Window close / DJ off / track change during a WAV break -> stop WAV, music back up, never a pause or resume
        for (bool allowResume : {true, false}) {
            brk.BeginBreak(true);
            brk.OnWavResult(true);
            ef = brk.Cancel(allowResume);
            CHECK(ef.stopWav && ef.unduck && !ef.resumePlayer && !brk.active() && !brk.ducked());
        }

        // Duck level and the fade back up
        CHECK(kDuckLevel >= 0.4f && kDuckLevel <= 0.5f);
        VolumeDuck vd;
        float duckedTo = 0.0f;
        CHECK(vd.Begin(0.8f, &duckedTo) && std::fabs(duckedTo - 0.8f * kDuckLevel) < 1e-6f);
        CHECK(FadeVolume(0.2f, 0.8f, 0.0, 0.8) == 0.2f);
        CHECK(FadeVolume(0.2f, 0.8f, 0.8, 0.8) == 0.8f);
        CHECK(FadeVolume(0.2f, 0.8f, 5.0, 0.8) == 0.8f);
        float mid = FadeVolume(0.2f, 0.8f, 0.4, 0.8);
        CHECK(mid > 0.5f && mid < 0.8f);  // eases out: past halfway at the halfway time
        float prev = 0.2f;
        for (int i = 1; i <= 8; ++i) {
            float v = FadeVolume(0.2f, 0.8f, i * 0.1, 0.8);
            CHECK(v >= prev);
            prev = v;
        }

        // WAV header parser & PCM level
        std::string wavBytes;
        auto push32 = [&](uint32_t v) { for (int b = 0; b < 4; ++b) wavBytes.push_back((char)((v >> (b * 8)) & 0xFF)); };
        auto push16 = [&](uint16_t v) { wavBytes.push_back((char)(v & 0xFF)); wavBytes.push_back((char)((v >> 8) & 0xFF)); };
        uint32_t pcmBytes = 4800;
        wavBytes += "RIFF";
        push32(36 + pcmBytes);
        wavBytes += "WAVEfmt ";
        push32(16);
        push16(1);      // PCM
        push16(1);      // mono
        push32(24000);  // 24 kHz
        push32(48000);  // avg bytes/sec
        push16(2);      // block align
        push16(16);     // 16-bit
        wavBytes += "data";
        push32(pcmBytes);
        for (uint32_t i = 0; i < pcmBytes / 2; ++i)
            push16(i % 2 == 0 ? 12000 : (uint16_t)-12000);
        WavData wd;
        CHECK(ParseWavBytes(wavBytes, wd));
        CHECK(wd.channels == 1 && wd.sampleRate == 24000 && wd.bitsPerSample == 16);
        CHECK(wd.pcm.size() == pcmBytes);
        CHECK(std::fabs(wd.durationSeconds() - 0.1) < 1e-6);
        CHECK(DjWavLevel(wd, 2400) > 0.5);
        CHECK(!ParseWavBytes("not-a-wav", wd));
        std::string nonPcm = wavBytes;
        nonPcm[20] = 3;  // IEEE float instead of PCM
        CHECK(!ParseWavBytes(nonPcm, wd));

        // Intro-then-play state machine: happy WAV, WAV->SAPI fallback, SAPI only, SAPI fail, launch fail, process exit missing line, 8s timeout, speech timeout, cancel
        {
            DjIntroMachine intro;
            CHECK(!intro.active() && intro.state() == DjIntroMachine::State::Idle);
            auto e = intro.Begin(false);
            CHECK(!e.startDj && !e.startPlayback && !intro.active());

            // Launch fails -> starts playback immediately
            e = intro.Begin(true);
            CHECK(e.startDj && !e.startPlayback && intro.state() == DjIntroMachine::State::Waiting);
            e = intro.OnLaunchResult(false);
            CHECK(e.startPlayback && !intro.active());

            // Happy WAV path: wait -> line with WAV -> plays WAV -> WAV done -> starts playback
            e = intro.Begin(true);
            CHECK(intro.OnLaunchResult(true).startPlayback == false);
            CHECK(!intro.PollWait(1.5, false).startPlayback);
            e = intro.OnLineReady(true);
            CHECK(e.startWav && !e.startPlayback && intro.state() == DjIntroMachine::State::Wav);
            CHECK(!intro.OnWavResult(true).startPlayback);
            CHECK(!intro.PollSpeech(false, false, 1.0).startPlayback);
            e = intro.PollSpeech(true, false, 2.4);
            CHECK(e.stopWav && e.startPlayback && !intro.active());

            // WAV fails to start -> falls back to SAPI -> SAPI done -> starts playback
            intro.Begin(true);
            intro.OnLineReady(true);
            e = intro.OnWavResult(false);
            CHECK(e.stopWav && e.startSapi && !e.startPlayback && intro.state() == DjIntroMachine::State::Sapi);
            CHECK(!intro.OnSapiResult(true).startPlayback);
            CHECK(!intro.PollSpeech(false, false, 1.0).startPlayback);
            e = intro.PollSpeech(false, true, 2.2);
            CHECK(e.stopSapi && e.startPlayback && !intro.active());

            // Line without WAV -> SAPI -> SAPI fails -> starts playback immediately
            intro.Begin(true);
            e = intro.OnLineReady(false);
            CHECK(e.startSapi && !e.startPlayback && intro.state() == DjIntroMachine::State::Sapi);
            e = intro.OnSapiResult(false);
            CHECK(e.startPlayback && !intro.active());

            // Process exits without writing dj_line.json -> starts playback immediately
            intro.Begin(true);
            e = intro.PollWait(0.4, true);
            CHECK(e.startPlayback && !intro.active());

            // Waiting exceeds 8 seconds -> starts playback anyway
            intro.Begin(true);
            e = intro.PollWait(7.99, false);
            CHECK(!e.startPlayback && intro.state() == DjIntroMachine::State::Waiting);
            e = intro.PollWait(8.0, false);
            CHECK(e.startPlayback && !intro.active());

            // Speech safety timeout -> stops speech and starts playback
            intro.Begin(true);
            intro.OnLineReady(true);
            intro.OnWavResult(true);
            e = intro.PollSpeech(false, false, DjIntroMachine::kSpeechTimeoutSeconds);
            CHECK(e.stopWav && e.startPlayback && !intro.active());

            // Cancel during Waiting / Wav / Sapi never triggers startPlayback
            intro.Begin(true);
            e = intro.Cancel();
            CHECK(!e.startPlayback && !e.stopWav && !e.stopSapi && !intro.active());
            intro.Begin(true);
            intro.OnLineReady(true);
            e = intro.Cancel();
            CHECK(!e.startPlayback && e.stopWav && !intro.active());
            intro.Begin(true);
            intro.OnLineReady(false);
            e = intro.Cancel();
            CHECK(!e.startPlayback && e.stopSapi && !intro.active());
        }

        // Home with DJ list (kind=dj): Home stays full width, DJ tile & card play button & header DJ button open DJ screen and activate DJ
        View djSetView;
        const char* kDjHome =
            "P\tDJ\tdj\n"
            "T\tC:\\Music\\a.flac\tSexy Eyes\tDr. Hook\tClassic Rock\t104\t180\n"
            "T\tC:\\Music\\b.flac\tSeven Goblins\tMasayoshi Takanaka\tJazz\t137\t192\n"
            "T\tC:\\Music\\d.flac\tSlow Rain\tMira Vale\tambient\t70\t200\n"
            "P\tCalm Mix\tmood\n"
            "T\tC:\\Music\\d.flac\tSlow Rain\tMira Vale\tambient\t70\t200\n"
            "P\tRecently played\trecent\n"
            "T\tC:\\Music\\a.flac\tSexy Eyes\tDr. Hook\tClassic Rock\t104\t180\n"
            "P\tCalm Mix\tbrowse\n"
            "T\tC:\\Music\\d.flac\tSlow Rain\tMira Vale\tambient\t70\t200\n";
        CHECK(ParseHome(kDjHome, djSetView.library));
        djSetView.SetNowPlaying({L"C:\\Music\\b.flac", L"Seven Goblins", L"Masayoshi Takanaka", 50.0, 192.0, 2, 0.7f});

        // Home uses full width, header DJ button present, DJ screen controls absent
        Render(djSetView, folder + L"\\dj_home.png");
        CHECK(djSetView.page() == View::Page::Home);
        CHECK(djSetView.main_rect().right == W - 8);
        CHECK(!IsRectEmpty(&djSetView.dj_btn_rect()));
        CHECK(IsRectEmpty(&djSetView.dj_next_rect()));
        CHECK(IsRectEmpty(&djSetView.dj_off_rect()));

        // Clicking sidebar DJ entry opens DJ screen and activates DJ (no top tiles without a frequent list)
        CHECK(djSetView.shortcut_tile_rects().empty());
        {
            RECT dt = djSetView.dj_btn_rect();
            Action tileAct;
            CHECK(djSetView.Click((dt.left + dt.right) / 2, (dt.top + dt.bottom) / 2, &tileAct));
            CHECK(tileAct.type == Action::ActivateDj && tileAct.list == 0);
        }
        CHECK(djSetView.page() == View::Page::Dj && djSetView.dj().enabled && djSetView.dj().setActive);
        Render(djSetView, folder + L"\\dj_set_screen.png");

        // Deactivate via Off button on DJ screen, then Back to Home so we can test DJ card play button too
        Action offAct;
        RECT offRc = djSetView.dj_off_rect();
        CHECK(!IsRectEmpty(&offRc));
        CHECK(djSetView.Click((offRc.left + offRc.right) / 2, (offRc.top + offRc.bottom) / 2, &offAct));
        CHECK(offAct.type == Action::ToggleDj && !djSetView.dj().enabled && djSetView.page() == View::Page::Dj);
        RECT backRc = djSetView.dj_back_rect();
        CHECK(!IsRectEmpty(&backRc));
        Action backAct;
        CHECK(djSetView.Click((backRc.left + backRc.right) / 2, (backRc.top + backRc.bottom) / 2, &backAct));
        CHECK(djSetView.page() == View::Page::Home);
        Render(djSetView, folder + L"\\dj_home_rehidden.png");

        // Find and click the play button on the first card ("DJ") in Made for you -> opens DJ screen & activates DJ
        int djPlayX = -1, djPlayY = -1;
        for (int y = djSetView.main_rect().top + 100; y < H - 90 && djPlayX < 0; y += 6) {
            for (int x = djSetView.main_rect().left + 120; x < djSetView.main_rect().left + 260 && djPlayX < 0; x += 6) {
                View probe = djSetView;
                Action pa;
                probe.Click(x, y, &pa);
                if (pa.type == Action::ActivateDj && pa.list == 0) {
                    djPlayX = x;
                    djPlayY = y;
                }
            }
        }
        CHECK(djPlayX > 0);
        if (djPlayX > 0) {
            djSetView.MouseMove(djPlayX, djPlayY);
            Render(djSetView, folder + L"\\dj_home_card_hover.png");
            Action playDj;
            CHECK(djSetView.Click(djPlayX, djPlayY, &playDj));
            CHECK(playDj.type == Action::ActivateDj && playDj.list == 0);
            CHECK(djSetView.library.lists[playDj.list].kind == L"dj");
            CHECK(djSetView.page() == View::Page::Dj && djSetView.dj().enabled && djSetView.dj().setActive);
        }

        // With setActive = true and enabled = true on DJ screen: DJ (Next) button is visible & emits Action::Next
        djSetView.MouseMove(-1, -1);
        DjState setOn{true, false, 1.2, 0.0, L"", 0.0, true};
        CHECK(djSetView.SetDj(setOn));
        Render(djSetView, folder + L"\\dj_screen_idle_set.png");
        RECT nxt = djSetView.dj_next_rect();
        CHECK(!IsRectEmpty(&nxt));
        CHECK(nxt.left >= djSetView.main_rect().left && nxt.right <= djSetView.main_rect().right);
        CHECK(nxt.bottom <= djSetView.main_rect().bottom);
        Action nxtAct;
        djSetView.Click((nxt.left + nxt.right) / 2, (nxt.top + nxt.bottom) / 2, &nxtAct);
        CHECK(nxtAct.type == Action::Next);

        // Speaking state on DJ screen with track playing, caption, DJ and Off buttons
        DjState setSpeak{true, true, 1.8, 0.72, L"Up next, Seven Goblins by Masayoshi Takanaka, keeping the late afternoon energy rolling.", 4.0, true};
        CHECK(djSetView.SetDj(setSpeak));
        Render(djSetView, folder + L"\\dj_screen_speaking.png");

        // Turning DJ off clears Off button hit while keeping the center DJ button wired to start the DJ again
        DjState setToggledOff{false, false, 1.8, 0.0, L"", 0.0, false};
        CHECK(djSetView.SetDj(setToggledOff));
        Render(djSetView, folder + L"\\dj_set_off.png");
        CHECK(IsRectEmpty(&djSetView.dj_off_rect()));
        RECT restartRc = djSetView.dj_next_rect();
        CHECK(!IsRectEmpty(&restartRc));
        Action restartAct;
        CHECK(djSetView.Click((restartRc.left + restartRc.right) / 2, (restartRc.top + restartRc.bottom) / 2, &restartAct));
        CHECK(restartAct.type == Action::ActivateDj && restartAct.list == 0 && djSetView.dj().enabled);
    }

    // Mood cover color mapping (DESIGN.md 8 existing pairs only), optional subtitle parsing, tile rendering, and opened-list event
    {
        auto rgbEq = [](Rgb a, Rgb b) { return a.r == b.r && a.g == b.g && a.b == b.b; };
        auto pairEq = [&](CoverPair a, CoverPair b) { return rgbEq(a.light, b.light) && rgbEq(a.dark, b.dark); };
        const CoverPair allowed[8] = {
            {{0x4C, 0x8F, 0x9A}, {0x16, 0x30, 0x3A}},  // Harbor
            {{0x6A, 0x68, 0xA8}, {0x1E, 0x1C, 0x3E}},  // Dusk violet
            {{0xC8, 0x66, 0x4F}, {0x3A, 0x1A, 0x1A}},  // Ember
            {{0x5F, 0x8F, 0x72}, {0x14, 0x28, 0x1F}},  // Moss
            {{0x8A, 0x5B, 0x86}, {0x2A, 0x17, 0x30}},  // Plum
            {{0x6F, 0x86, 0xA6}, {0x1C, 0x28, 0x3C}},  // Steel
            {{0xB4, 0x98, 0x66}, {0x3A, 0x2E, 0x1A}},  // Sand
            {{0xB8, 0x72, 0x7E}, {0x33, 0x18, 0x1F}},  // Rose clay
        };
        const wchar_t* moodNames[] = {
            L"Calm", L"Energetic", L"Focus", L"Late night", L"late_night",
            L"Romance", L"Love songs", L"love_songs", L"Bedroom pop", L"bedroom_pop",
            L"Heartbreak", L"Chill pop", L"chill_pop", L"Feel good", L"feel_good",
            L"Workout", L"Rainy day", L"rainy_day", L"Road trip", L"road_trip",
        };
        for (const wchar_t* m : moodNames) {
            CoverPair p = CoverFor(m);
            bool inPalette = false;
            for (const CoverPair& k : allowed)
                if (pairEq(p, k))
                    inPalette = true;
            CHECK(inPalette);
        }
        CHECK(pairEq(CoverFor(L"Calm"), allowed[0]));
        CHECK(pairEq(CoverFor(L"Late night"), allowed[1]));
        CHECK(pairEq(CoverFor(L"Energetic"), allowed[2]));
        CHECK(pairEq(CoverFor(L"Focus"), allowed[5]));
        CHECK(pairEq(CoverFor(L"Romance"), allowed[7]));
        CHECK(pairEq(CoverFor(L"Heartbreak"), allowed[4]));
        CHECK(pairEq(CoverFor(L"Feel good"), allowed[6]));
        CHECK(pairEq(CoverFor(L"Road trip"), allowed[3]));
        CHECK(pairEq(CoverFor(L"Love songs"), CoverFor(L"love_songs")));
        CHECK(pairEq(CoverFor(L"Bedroom pop"), CoverFor(L"bedroom_pop")));
        CHECK(pairEq(CoverFor(L"Chill pop"), CoverFor(L"chill_pop")));
        CHECK(pairEq(CoverFor(L"Rainy day"), CoverFor(L"rainy_day")));

        const char* kMoodTsv =
            "P\tDJ\tdj\n"
            "T\tC:\\Music\\a.flac\tOne\tArt1\tambient\t70\t200\n"
            "P\tSlow Dance Hours\tmood\tRomance\n"
            "T\tC:\\Music\\r.flac\tClose\tArt2\tsoul\t78\t210\n"
            "P\tSoft Light Sunday\tmood\tCalm\n"
            "T\tC:\\Music\\c.flac\tQuiet\tArt3\tambient\t68\t220\n"
            "P\tMile Marker Forty\tmood\tRoad trip\n"
            "T\tC:\\Music\\rt.flac\tOpen\tArt4\tclassic rock\t116\t230\n"
            "P\tFinal Mile Push\tmood\tWorkout\n"
            "T\tC:\\Music\\w.flac\tRun\tArt5\tedm\t138\t190\n"
            "P\tGrey Window Glass\tmood\tRainy day\n"
            "T\tC:\\Music\\rd.flac\tDrops\tArt6\trainy\t72\t205\n"
            "P\tCalm Mix\tbrowse\n"
            "T\tC:\\Music\\c.flac\tQuiet\tArt3\tambient\t68\t220\n"
            "P\tRomance Mix\tbrowse\n"
            "T\tC:\\Music\\r.flac\tClose\tArt2\tsoul\t78\t210\n"
            "P\tRoad Trip Mix\tbrowse\n"
            "T\tC:\\Music\\rt.flac\tOpen\tArt4\tclassic rock\t116\t230\n"
            "P\tWorkout Mix\tbrowse\n"
            "T\tC:\\Music\\w.flac\tRun\tArt5\tedm\t138\t190\n"
            "P\tRainy Day Mix\tbrowse\n"
            "T\tC:\\Music\\rd.flac\tDrops\tArt6\trainy\t72\t205\n";
        View mv2;
        CHECK(ParseHome(kMoodTsv, mv2.library));
        CHECK(mv2.library.lists.size() == 11);
        CHECK(mv2.library.lists[0].subtitle.empty());
        CHECK(mv2.library.lists[1].name == L"Slow Dance Hours");
        CHECK(mv2.library.lists[1].subtitle == L"Romance");
        CHECK(mv2.library.lists[3].subtitle == L"Road trip");

        std::wstring artTeal = folder + L"\\mood_art_teal.jpg";
        std::wstring artIndigo = folder + L"\\mood_art_indigo.jpg";
        std::wstring artRose = folder + L"\\mood_art_rose.jpg";
        std::wstring artIvory = folder + L"\\mood_art_ivory.jpg";
        std::wstring artSage = folder + L"\\mood_art_sage.jpg";
        std::wstring artAmber = folder + L"\\mood_art_amber.jpg";
        std::wstring artEmber = folder + L"\\mood_art_ember.jpg";
        CHECK(SaveSolidJpg(artTeal, {42, 134, 148}, {24, 86, 102}));
        CHECK(SaveSolidJpg(artIndigo, {88, 92, 178}, {46, 48, 112}));
        CHECK(SaveSolidJpg(artRose, {196, 102, 122}, {132, 54, 78}));
        CHECK(SaveSolidJpg(artIvory, {242, 232, 222}, {224, 212, 200}));
        CHECK(SaveSolidJpg(artSage, {84, 152, 108}, {46, 94, 68}));
        CHECK(SaveSolidJpg(artAmber, {206, 154, 74}, {154, 98, 42}));
        CHECK(SaveSolidJpg(artEmber, {212, 98, 68}, {148, 52, 38}));

        // Populate browse lists with tracks carrying distinct covers, duplicates, 1-cover, and 0-cover fallbacks
        mv2.library.lists[6].tracks.push_back({L"C:\\Music\\c_dup.flac", L"Drift", L"Art3", L"ambient", artTeal, 68, 200});
        mv2.library.lists[6].tracks[0].art = artTeal;
        mv2.library.lists[6].tracks.push_back({L"C:\\Music\\c2.flac", L"Still", L"Art3b", L"ambient", artIndigo, 72, 210});
        mv2.library.lists[7].tracks[0].art = artRose;
        mv2.library.lists[7].tracks.push_back({L"C:\\Music\\r2.flac", L"Silk", L"Art2b", L"soul", artIvory, 82, 215});
        mv2.library.lists[8].tracks[0].art = artSage;
        mv2.library.lists[8].tracks.push_back({L"C:\\Music\\rt2.flac", L"Highway", L"Art4b", L"rock", artAmber, 120, 225});
        mv2.library.lists[9].tracks[0].art = artEmber;  // 1 cover only -> falls back to CoverFor(Workout)

        Render(mv2, folder + L"\\mood_tiles.png");
        Render(mv2, folder + L"\\mood_tiles_narrow.png", 700, H);

        // Locate exact hit rectangle of a browse tile on Home via Click()
        auto findBrowseTile = [&](const View& target, int listIdx, int width) -> RECT {
            RECT mr = target.main_rect();
            int hitX = -1, hitY = -1;
            for (int y = mr.top + 70; y < mr.bottom && hitX < 0; y += 6) {
                for (int x = mr.left + 8; x < mr.right - 8 && hitX < 0; x += 8) {
                    View probe = target;
                    Action a;
                    probe.Click(x, y, &a);
                    if (a.type == Action::OpenList && a.list == listIdx) {
                        hitX = x;
                        hitY = y;
                    }
                }
            }
            if (hitX < 0)
                return RECT{};
            auto hitsList = [&](int x, int y) {
                View probe = target;
                Action a;
                probe.Click(x, y, &a);
                return a.type == Action::OpenList && a.list == listIdx;
            };
            int left = hitX, right = hitX + 1, top = hitY, bottom = hitY + 1;
            while (left > mr.left && hitsList(left - 1, hitY)) --left;
            while (right < mr.right && hitsList(right, hitY)) ++right;
            while (top > mr.top && hitsList(hitX, top - 1)) --top;
            while (bottom < mr.bottom && hitsList(hitX, bottom)) ++bottom;
            (void)width;
            return RECT{left, top, right, bottom};
        };

        // Narrow layout (700px) on Browse all wraps responsive grid onto multiple rows without overlapping or clipping
        {
            View narrowTiles = mv2;
            Action ba;
            RECT brc = narrowTiles.browse_btn_rect();
            CHECK(narrowTiles.Click((brc.left + brc.right) / 2, (brc.top + brc.bottom) / 2, &ba));
            RenderPixels(narrowTiles, 700, H);
            RECT r0 = findBrowseTile(narrowTiles, 6, 700);
            RECT r4 = findBrowseTile(narrowTiles, 10, 700);
            CHECK(!IsRectEmpty(&r0) && !IsRectEmpty(&r4));
            CHECK(r0.bottom - r0.top >= 60);
            CHECK(r4.top > r0.bottom);
            RECT nmr = narrowTiles.main_rect();
            CHECK(r4.right <= nmr.right && r0.left >= nmr.left);
        }

        // Pixel verification: two covers blended smoothly, dark bottom gradient over bright covers, fallbacks, click & cache reuse
        {
            std::wstring artBlue = folder + L"\\tile_blue.jpg";
            std::wstring artRed = folder + L"\\tile_red.jpg";
            std::wstring artWhite = folder + L"\\tile_white.jpg";
            std::wstring artCream = folder + L"\\tile_cream.jpg";
            CHECK(SaveSolidJpg(artBlue, {30, 90, 210}, {30, 90, 210}));
            CHECK(SaveSolidJpg(artRed, {220, 70, 45}, {220, 70, 45}));
            CHECK(SaveSolidJpg(artWhite, {245, 245, 245}, {245, 245, 245}));
            CHECK(SaveSolidJpg(artCream, {240, 238, 232}, {240, 238, 232}));

            View tv;
            Library lib;
            lib.lists.push_back({L"Calm Mix", L"browse", {
                {L"C:\\Music\\t1.flac", L"One", L"A1", L"ambient", artBlue, 70, 180},
                {L"C:\\Music\\t1b.flac", L"Dup", L"A1", L"ambient", artBlue, 72, 180},  // duplicate art skipped
                {L"C:\\Music\\t2.flac", L"Two", L"A2", L"ambient", artRed, 75, 180},
            }});
            lib.lists.push_back({L"Romance Mix", L"browse", {
                {L"C:\\Music\\w1.flac", L"Bright1", L"A3", L"soul", artWhite, 80, 180},
                {L"C:\\Music\\w2.flac", L"Bright2", L"A4", L"soul", artCream, 82, 180},
            }});
            lib.lists.push_back({L"Energetic Mix", L"browse", {
                {L"C:\\Music\\e1.flac", L"Spark", L"A5", L"rock", artBlue, 130, 180},
                {L"C:\\Music\\e2.flac", L"NoArt", L"A6", L"rock", L"", 132, 180},
            }});
            lib.lists.push_back({L"Focus Mix", L"browse", {
                {L"C:\\Music\\f1.flac", L"Missing", L"A7", L"lofi", folder + L"\\does_not_exist.jpg", 90, 180},
                {L"C:\\Music\\f2.flac", L"Plain", L"A8", L"lofi", L"", 92, 180},
            }});
            tv.SetLibrary(lib);

            std::vector<uint32_t> px1 = RenderPixels(tv);
            unsigned builds1 = tv.browse_tile_builds();
            CHECK(builds1 == 4);

            auto chan = [](uint32_t px, int shift) { return (int)((px >> shift) & 0xFF); };
            auto at = [&](const std::vector<uint32_t>& buf, int x, int y) { return buf[(size_t)y * W + x]; };

            // 1) Two covers blended smoothly: left (blue), middle (blend), right (red), no hard seam
            RECT t0 = findBrowseTile(tv, 0, W);
            CHECK(!IsRectEmpty(&t0) && (t0.bottom - t0.top) >= 60);
            if (!IsRectEmpty(&t0) && (t0.bottom - t0.top) >= 60) {
                int tw = t0.right - t0.left, th = t0.bottom - t0.top;
                int sy = t0.top + (int)(th * 0.25);
                int lx = t0.left + (int)(tw * 0.14);
                int mx = t0.left + (int)(tw * 0.50);
                int rx = t0.left + (int)(tw * 0.86);
                uint32_t pL = at(px1, lx, sy), pM = at(px1, mx, sy), pR = at(px1, rx, sy);
                CHECK(chan(pL, 0) > chan(pL, 16) + 80);   // left is blue
                CHECK(chan(pR, 16) > chan(pR, 0) + 80);   // right is red
                CHECK(pM != pL && pM != pR);
                CHECK(chan(pM, 16) > chan(pL, 16) + 25 && chan(pM, 16) < chan(pR, 16) - 25);
                CHECK(chan(pM, 0) > chan(pR, 0) + 25 && chan(pM, 0) < chan(pL, 0) - 25);
                int maxStep = 0;
                for (int x = t0.left + (int)(tw * 0.30); x < t0.left + (int)(tw * 0.70); ++x) {
                    uint32_t a = at(px1, x, sy), b = at(px1, x + 1, sy);
                    maxStep = std::max(maxStep, std::abs(chan(a, 16) - chan(b, 16)));
                    maxStep = std::max(maxStep, std::abs(chan(a, 8) - chan(b, 8)));
                    maxStep = std::max(maxStep, std::abs(chan(a, 0) - chan(b, 0)));
                }
                CHECK(maxStep <= 24);
            }

            // 2) Name text area is darkened even over near-white covers, and white bold title pixels are readable
            RECT t1 = findBrowseTile(tv, 1, W);
            CHECK(!IsRectEmpty(&t1) && (t1.bottom - t1.top) >= 60);
            if (!IsRectEmpty(&t1) && (t1.bottom - t1.top) >= 60) {
                int tw = t1.right - t1.left;
                uint32_t pTop = at(px1, t1.left + tw / 2, t1.top + 10);
                uint32_t pBotBg = at(px1, t1.right - 14, t1.bottom - 10);
                int topLuma = chan(pTop, 16) + chan(pTop, 8) + chan(pTop, 0);
                int botLuma = chan(pBotBg, 16) + chan(pBotBg, 8) + chan(pBotBg, 0);
                CHECK(topLuma > 550);
                CHECK(botLuma < 260);
                CHECK(topLuma - botLuma > 280);
                int brightTextPx = 0;
                for (int y = t1.bottom - 26; y < t1.bottom - 6; ++y) {
                    for (int x = t1.left + 10; x < t1.left + 80; ++x) {
                        uint32_t px = at(px1, x, y);
                        if (chan(px, 16) > 210 && chan(px, 8) > 210 && chan(px, 0) > 210)
                            ++brightTextPx;
                    }
                }
                CHECK(brightTextPx > 25);
            }

            // 3) 1-cover + CoverFor() fallback (Energetic: blue cover + Ember family) and 0-cover fallback (Focus: Steel)
            RECT t2 = findBrowseTile(tv, 2, W);
            RECT t3 = findBrowseTile(tv, 3, W);
            CHECK(!IsRectEmpty(&t2) && !IsRectEmpty(&t3));
            if (!IsRectEmpty(&t2) && !IsRectEmpty(&t3)) {
                int sy2 = t2.top + (t2.bottom - t2.top) / 4;
                uint32_t p2L = at(px1, t2.left + (t2.right - t2.left) / 6, sy2);
                uint32_t p2M = at(px1, (t2.left + t2.right) / 2, sy2);
                uint32_t p2R = at(px1, t2.right - (t2.right - t2.left) / 6, sy2);
                CHECK(chan(p2L, 0) > chan(p2L, 16) + 80);   // left is blue cover
                CHECK(chan(p2R, 16) > chan(p2R, 0) + 40);   // right falls back to Ember (reddish)
                CHECK(p2M != p2L && p2M != p2R);
                uint32_t p3L = at(px1, t3.left + 24, t3.top + 14);
                CHECK(chan(p3L, 0) > chan(p3L, 16));        // Focus falls back to Steel (cool blue)
            }

            // 4) Cached tile reused across identical repaint, hover, and scroll
            std::vector<uint32_t> px2 = RenderPixels(tv);
            CHECK(tv.browse_tile_builds() == builds1);
            CHECK(px2 == px1);

            if (!IsRectEmpty(&t0)) {
                CHECK(tv.MouseMove((t0.left + t0.right) / 2, (t0.top + t0.bottom) / 2));
                std::vector<uint32_t> pxHover = RenderPixels(tv);
                CHECK(tv.browse_tile_builds() == builds1);
                CHECK(pxHover != px1);
                tv.MouseMove(-1, -1);
                std::vector<uint32_t> pxUnhover = RenderPixels(tv);
                CHECK(tv.browse_tile_builds() == builds1);
                CHECK(pxUnhover == px1);
            }

            // Scroll reuse: scrolling Home keeps cached browse tiles without recomposing
            CHECK(mv2.Wheel(-40));
            unsigned mvBuildsBeforeScroll = mv2.browse_tile_builds();
            RenderPixels(mv2);
            CHECK(mv2.browse_tile_builds() == mvBuildsBeforeScroll);
            mv2.Wheel(40);

            // Resize builds tiles for new width; SetLibrary drops the cache when library reloads
            RenderPixels(tv, 760, H);
            unsigned buildsResized = tv.browse_tile_builds();
            CHECK(buildsResized > builds1);
            tv.SetLibrary(lib);
            RenderPixels(tv);
            unsigned buildsReloaded = tv.browse_tile_builds();
            CHECK(buildsReloaded > buildsResized);
            std::wstring artGreen = folder + L"\\tile_green.jpg";
            CHECK(SaveSolidJpg(artGreen, {40, 190, 90}, {40, 190, 90}));
            lib.lists[0].tracks[0].art = artGreen;
            tv.SetLibrary(lib);
            std::vector<uint32_t> pxReloaded = RenderPixels(tv);
            CHECK(tv.browse_tile_builds() > buildsReloaded);
            if (!IsRectEmpty(&t0)) {
                uint32_t pNewL = at(pxReloaded, t0.left + (t0.right - t0.left) / 6, t0.top + (t0.bottom - t0.top) / 4);
                CHECK(chan(pNewL, 8) > chan(pNewL, 0) + 60);  // left cover updated to green
            }

            // Two moods with the same songs do not show the same pictures
            {
                View same;
                Library two;
                const std::vector<TrackItem> songs = {
                    {L"C:\\Music\\s1.flac", L"1", L"A1", L"pop", artBlue, 90, 180},
                    {L"C:\\Music\\s2.flac", L"2", L"A2", L"pop", artRed, 90, 180},
                    {L"C:\\Music\\s3.flac", L"3", L"A3", L"pop", artWhite, 90, 180},
                    {L"C:\\Music\\s4.flac", L"4", L"A4", L"pop", artGreen, 90, 180},
                };
                two.lists.push_back({L"Calm Mix", L"browse", songs});
                two.lists.push_back({L"Rainy Day Mix", L"browse", songs});
                same.SetLibrary(two);
                std::vector<uint32_t> both = RenderPixels(same);
                RECT first = findBrowseTile(same, 0, W), second = findBrowseTile(same, 1, W);
                CHECK(!IsRectEmpty(&first) && !IsRectEmpty(&second));
                if (!IsRectEmpty(&first) && !IsRectEmpty(&second)) {
                    auto left = [&](const RECT& r) {
                        return at(both, r.left + (r.right - r.left) / 6, r.top + (r.bottom - r.top) / 4);
                    };
                    uint32_t one = left(first), other = left(second);
                    CHECK(std::abs(chan(one, 0) - chan(other, 0)) + std::abs(chan(one, 8) - chan(other, 8)) +
                              std::abs(chan(one, 16) - chan(other, 16)) > 60);
                }
            }

            // The DJ cover shows the covers of its set behind the headphones
            {
                auto djPixel = [&](const std::wstring& art) {
                    View dj;
                    Library one;
                    one.lists.push_back({L"DJ", L"dj", {{L"C:\\Music\\d.flac", L"D", L"A", L"pop", art, 90, 180}}});
                    dj.SetLibrary(one);
                    std::vector<uint32_t> buf = RenderPixels(dj);
                    RECT r = dj.dj_btn_rect();
                    CHECK(!IsRectEmpty(&r));
                    if (IsRectEmpty(&r))
                        return 0u;
                    return (unsigned)at(buf, r.left + 14, r.top + 14);
                };
                unsigned with = djPixel(artBlue), without = djPixel(L"");
                CHECK(chan(with, 0) - chan(with, 16) > chan(without, 0) - chan(without, 16) + 40);  // bluer
            }

            // Click behavior unchanged: clicking a browse tile opens its playlist page
            if (!IsRectEmpty(&t0)) {
                Action clickTile;
                CHECK(tv.Click((t0.left + t0.right) / 2, (t0.top + t0.bottom) / 2, &clickTile));
                CHECK(clickTile.type == Action::OpenList && clickTile.list == 0);
                CHECK(tv.page() == View::Page::Playlist && tv.current_list() == 0);
            }
        }

        // Measure steady-state Home page paint time with mood tiles
        {
            RenderPixels(mv2);
            RenderPixels(mv2);
            LARGE_INTEGER freq{}, tStart{}, tEnd{};
            QueryPerformanceFrequency(&freq);
            HDC screen = GetDC(nullptr);
            HDC memDc = CreateCompatibleDC(screen);
            BITMAPINFO info{};
            info.bmiHeader = {sizeof(BITMAPINFOHEADER), W, -H, 1, 32, BI_RGB};
            void* bits = nullptr;
            HBITMAP bmp = CreateDIBSection(memDc, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
            HGDIOBJ old = SelectObject(memDc, bmp);
            QueryPerformanceCounter(&tStart);
            for (int f = 0; f < 30; ++f)
                mv2.Paint(memDc, W, H);
            QueryPerformanceCounter(&tEnd);
            SelectObject(memDc, old);
            DeleteObject(bmp);
            DeleteDC(memDc);
            ReleaseDC(nullptr, screen);
            double msPerFrame = (double)(tEnd.QuadPart - tStart.QuadPart) * 1000.0 / (double)freq.QuadPart / 30.0;
            printf("home_tiles_paint_ms=%.2f\n", msPerFrame);
        }

        // Click "Slow Dance Hours" card on Home -> OpenList action carries list index and navigates to playlist page
        mv2.MouseMove(500, 400);
        mv2.Wheel(-600);
        RenderPixels(mv2);
        Action openAct;
        int tileX = -1, tileY = -1;
        for (int y = mv2.main_rect().top + 10; y < mv2.main_rect().bottom - 10 && tileX < 0; y += 8) {
            for (int x = mv2.main_rect().left + 10; x < mv2.main_rect().right - 10 && tileX < 0; x += 12) {
                View probe = mv2;
                Action a;
                probe.Click(x, y, &a);
                if (a.type == Action::OpenList && a.list == 1) {
                    tileX = x;
                    tileY = y;
                }
            }
        }
        CHECK(tileX > 0);
        if (tileX > 0) {
            CHECK(mv2.Click(tileX, tileY, &openAct));
            CHECK(openAct.type == Action::OpenList && openAct.list == 1);
            CHECK(mv2.page() == View::Page::Playlist);
            Render(mv2, folder + L"\\mood_playlist.png");
        }
        {
            RECT br = mv2.browse_btn_rect();
            CHECK(!IsRectEmpty(&br));
            CHECK(mv2.Click((br.left + br.right) / 2, (br.top + br.bottom) / 2, &openAct));
        }
        Render(mv2, folder + L"\\mood_browse.png");

        CHECK(FormatOpenedEvent(L"2026-11-20", L"Slow Dance Hours", L"Romance") ==
              "{\"day\":\"2026-11-20\",\"name\":\"Slow Dance Hours\",\"subtitle\":\"Romance\"}\n");
        std::wstring openedPath = folder + L"\\opened_lists.jsonl";
        DeleteFileW(openedPath.c_str());
        CHECK(AppendOpenedEventFile(openedPath, L"2026-11-20", L"Slow Dance Hours", L"Romance"));
        CHECK(ReadFileBytes(openedPath).find("\"subtitle\":\"Romance\"") != std::string::npos);
    }

    // Screen transitions: pages ease in, the Now Playing screen slides up and fades, and nothing animates when turned off
    {
        static ULONGLONG fakeNow = 10000;
        View::clock = [] { return fakeNow; };
        View::animations_enabled = true;

        CHECK(EaseOutCubic(0.0f) == 0.0f && EaseOutCubic(1.0f) == 1.0f && EaseOutCubic(2.0f) == 1.0f && EaseOutCubic(-1.0f) == 0.0f);
        CHECK(EaseOutCubic(0.5f) > 0.5f && EaseOutCubic(0.25f) < EaseOutCubic(0.5f));  // quick at the start, slow at the end
        CHECK(AnimProgress(100, 100, 200) == 0.0f && AnimProgress(100, 200, 200) == 0.5f && AnimProgress(100, 300, 200) == 1.0f &&
              AnimProgress(100, 50, 200) == 0.0f && AnimProgress(100, 150, 0) == 1.0f);

        View v;
        CHECK(ParseHome(kHome, v.library));
        NowPlaying np{L"C:\\Music\\b.flac", L"Seven Goblins", L"Masayoshi Takanaka", 42.0, 192.0, 2, 0.72f, true, true};
        v.SetNowPlaying(np);
        Render(v, folder + L"\\anim_start.png");
        CHECK(!v.Animating() && !v.Advance());  // the first paint is not a transition

        // A page change starts a transition that runs for kPageAnimMs and then settles with one last repaint
        Action none;
        {
            RECT br = v.browse_btn_rect();
            CHECK(v.Click((br.left + br.right) / 2, (br.top + br.bottom) / 2, &none));
        }
        CHECK(v.page() == View::Page::Search && !v.Animating());  // detected at the next paint or step
        CHECK(v.Advance() && v.Animating());
        fakeNow += kPageAnimMs / 2;
        Render(v, folder + L"\\anim_page_half.png");
        CHECK(v.Animating());
        fakeNow += kPageAnimMs;
        CHECK(v.Advance());          // the frame that finishes still asks for a repaint
        CHECK(!v.Animating());
        CHECK(!v.Advance());         // and then it is quiet again
        Render(v, folder + L"\\anim_page_done.png");

        // Going back and opening a list animate too
        {
            RECT hb = v.home_btn_rect();
            CHECK(v.Click((hb.left + hb.right) / 2, (hb.top + hb.bottom) / 2, &none));
        }
        CHECK(v.Advance() && v.Animating());
        fakeNow += kPageAnimMs + 1;
        CHECK(v.Advance() && !v.Animating());

        // Right Panel (Now Playing): fades cleanly while opening/closing over kNowAnimMs
        v.SetNowViewOpen(false);
        RECT btn = v.now_view_btn_rect();
        Action act;
        CHECK(v.Click((btn.left + btn.right) / 2, (btn.top + btn.bottom) / 2, &act));
        CHECK(act.type == Action::ToggleNowView && v.now_view_open());
        CHECK(v.Advance() && v.Animating());
        fakeNow += kNowAnimMs / 3;
        Render(v, folder + L"\\anim_now_opening.png");
        CHECK(!IsRectEmpty(&v.now_view_rect()) && v.Animating());
        fakeNow += kNowAnimMs;
        CHECK(v.Advance());
        CHECK(!v.Animating());
        Render(v, folder + L"\\anim_now_open.png");
        CHECK(!IsRectEmpty(&v.now_view_rect()));

        CHECK(v.KeyDown(VK_ESCAPE, &act) && act.type == Action::ToggleNowView && !v.now_view_open());
        CHECK(v.Advance() && v.Animating());
        fakeNow += kNowAnimMs / 3;
        Render(v, folder + L"\\anim_now_closing.png");
        CHECK(IsRectEmpty(&v.now_view_rect()));  // closed panel immediately restores full main width
        fakeNow += kNowAnimMs;
        CHECK(v.Advance());
        Render(v, folder + L"\\anim_now_closed.png");
        CHECK(!v.Animating() && IsRectEmpty(&v.now_view_rect()));

        // Opening it from the saved flag at start-up is not animated, and with animations off nothing ever is
        View opened;
        CHECK(ParseHome(kHome, opened.library));
        opened.SetNowPlaying(np);
        opened.SetNowViewOpen(true);
        CHECK(!opened.Animating() && !opened.Advance());
        View::animations_enabled = false;
        View plain;
        CHECK(ParseHome(kHome, plain.library));
        Render(plain, folder + L"\\anim_off.png");
        {
            RECT pbr = plain.browse_btn_rect();
            CHECK(plain.Click((pbr.left + pbr.right) / 2, (pbr.top + pbr.bottom) / 2, &none));
        }
        CHECK(!plain.Advance() && !plain.Animating());
        View::clock = nullptr;
        View::clock = [] { return GetTickCount64(); };
    }

    // Profile avatar: default initial, menu ("Change profile picture" & "Settings"), square center-crop PNG, and circular rendering
    {
        View pv;
        CHECK(ParseHome(kHome, pv.library));
        pv.SetUserName(L"bailey");
        CHECK(pv.DefaultAvatarLetter() == L"B");
        pv.SetUserName(L"  alice");
        CHECK(pv.DefaultAvatarLetter() == L"A");
        pv.SetUserName(L"");
        CHECK(pv.DefaultAvatarLetter() == L"U");
        pv.SetUserName(L"bailey");
        Render(pv, folder + L"\\profile_default.png");

        RECT av = pv.avatar_rect();
        RECT sb = pv.search_rect();
        CHECK(!IsRectEmpty(&av));
        CHECK((av.right - av.left) == (av.bottom - av.top));
        CHECK(av.left > sb.right && av.right <= pv.top_bar_rect().right);
        CHECK(std::abs((av.top + av.bottom) - (sb.top + sb.bottom)) <= 2);

        // Clicking avatar opens the profile menu
        Action a;
        CHECK(pv.Click((av.left + av.right) / 2, (av.top + av.bottom) / 2, &a));
        CHECK(a.type == Action::None && pv.menu_open() && !pv.submenu_open());
        Render(pv, folder + L"\\profile_menu.png");
        RECT mr = pv.menu_rect();
        CHECK(!IsRectEmpty(&mr) && mr.top >= av.bottom && mr.right <= W && mr.left >= 0);

        // First menu item: "Change profile picture"
        CHECK(pv.Click((mr.left + mr.right) / 2, mr.top + 6 + 17, &a));
        CHECK(a.type == Action::ChangeProfilePicture && !pv.menu_open());

        // Re-open menu and click second item: "Settings"
        CHECK(pv.Click((av.left + av.right) / 2, (av.top + av.bottom) / 2, &a) && pv.menu_open());
        Render(pv, folder + L"\\profile_menu_2.png");
        mr = pv.menu_rect();
        CHECK(pv.Click((mr.left + mr.right) / 2, mr.top + 6 + 34 + 17, &a));
        CHECK(!pv.menu_open() && pv.page() == View::Page::Settings);
        Render(pv, folder + L"\\settings_from_menu.png");

        // Center-crop square save and circular avatar rendering
        std::wstring srcPath = folder + L"\\profile_src_wide.png";
        std::wstring srcPath2 = folder + L"\\profile_src_green.png";
        std::wstring dstPath = folder + L"\\profile.png";
        DeleteFileW(srcPath.c_str());
        DeleteFileW(srcPath2.c_str());
        DeleteFileW(dstPath.c_str());
        {
            Gdiplus::Bitmap wide(80, 40, PixelFormat32bppARGB);
            Gdiplus::Graphics wg(&wide);
            Gdiplus::SolidBrush edgeBrush(Gdiplus::Color(255, 20, 40, 220));   // blue outer sides
            Gdiplus::SolidBrush centerBrush(Gdiplus::Color(255, 220, 60, 40)); // red center square
            wg.FillRectangle(&edgeBrush, 0, 0, 80, 40);
            wg.FillRectangle(&centerBrush, 20, 0, 40, 40);
            CLSID png{};
            UINT count = 0, size = 0;
            Gdiplus::GetImageEncodersSize(&count, &size);
            std::string buf(size, '\0');
            auto* enc = reinterpret_cast<Gdiplus::ImageCodecInfo*>(&buf[0]);
            Gdiplus::GetImageEncoders(count, size, enc);
            for (UINT i = 0; i < count; ++i)
                if (wcscmp(enc[i].MimeType, L"image/png") == 0)
                    png = enc[i].Clsid;
            CHECK(wide.Save(srcPath.c_str(), &png, nullptr) == Gdiplus::Ok);

            Gdiplus::Bitmap green(40, 60, PixelFormat32bppARGB);
            Gdiplus::Graphics gg(&green);
            Gdiplus::SolidBrush gEdge(Gdiplus::Color(255, 200, 200, 20));
            Gdiplus::SolidBrush gCenter(Gdiplus::Color(255, 30, 190, 90));
            gg.FillRectangle(&gEdge, 0, 0, 40, 60);
            gg.FillRectangle(&gCenter, 0, 10, 40, 40);
            CHECK(green.Save(srcPath2.c_str(), &png, nullptr) == Gdiplus::Ok);
        }
        CHECK(SaveSquareProfilePng(srcPath, dstPath));
        {
            Gdiplus::Bitmap cropped(dstPath.c_str());
            CHECK(cropped.GetLastStatus() == Gdiplus::Ok);
            CHECK(cropped.GetWidth() == 40 && cropped.GetHeight() == 40);
            Gdiplus::Color px;
            CHECK(cropped.GetPixel(2, 20, &px) == Gdiplus::Ok);
            CHECK(px.GetR() > 180 && px.GetB() < 80);  // center red square, not blue side bars
        }

        pv.SetProfileImage(dstPath);
        Render(pv, folder + L"\\profile_avatar.png");
        {
            Gdiplus::Bitmap rendered((folder + L"\\profile_avatar.png").c_str());
            CHECK(rendered.GetLastStatus() == Gdiplus::Ok);
            int cx = (av.left + av.right) / 2;
            int cy = (av.top + av.bottom) / 2;
            Gdiplus::Color centerPx, cornerPx;
            CHECK(rendered.GetPixel(cx, cy, &centerPx) == Gdiplus::Ok);
            CHECK(rendered.GetPixel(av.left, av.top, &cornerPx) == Gdiplus::Ok);
            CHECK(centerPx.GetR() > 170 && centerPx.GetB() < 80);  // red image inside circle
            CHECK(cornerPx.GetR() < 60 && cornerPx.GetB() < 80);   // dark background outside circle corner
        }

        // Replacing profile.png at the same path invalidates cached image and updates pixels
        pv.InvalidateArt(dstPath);
        CHECK(SaveSquareProfilePng(srcPath2, dstPath));
        pv.SetProfileImage(dstPath);
        Render(pv, folder + L"\\profile_avatar_updated.png");
        {
            Gdiplus::Bitmap rendered((folder + L"\\profile_avatar_updated.png").c_str());
            int cx = (av.left + av.right) / 2;
            int cy = (av.top + av.bottom) / 2;
            Gdiplus::Color centerPx;
            CHECK(rendered.GetPixel(cx, cy, &centerPx) == Gdiplus::Ok);
            CHECK(centerPx.GetG() > 150 && centerPx.GetR() < 80);  // updated to green
        }
    }

    // Settings tab: sidebar nav, music_dirs.txt persistence, toggles (crossfade, equalizer, DJ, animations), folder remove
    {
        std::wstring dirsPath = folder + L"\\music_dirs.txt";
        DeleteFileW(dirsPath.c_str());
        {
            std::vector<std::wstring> parsed;
            CHECK(ParseMusicDirs("# comment line\r\n\r\n  C:\\Music  \nD:\\Flac\nc:\\music\n", parsed));
            CHECK(parsed.size() == 2 && parsed[0] == L"C:\\Music" && parsed[1] == L"D:\\Flac");
            CHECK(SaveMusicDirsFile(dirsPath, parsed));
            std::vector<std::wstring> reloaded;
            CHECK(LoadMusicDirsFile(dirsPath, reloaded));
            CHECK(reloaded == parsed);
        }

        View sv;
        CHECK(ParseHome(kHome, sv.library));
        SettingsState st;
        st.crossfade = true;
        st.equalizer = false;
        st.animations = true;
        st.musicDirs = {L"C:\\Music", L"D:\\Flac"};
        CHECK(sv.SetSettings(st));
        CHECK(!sv.SetSettings(st));
        View::animations_enabled = false;
        Render(sv, folder + L"\\home_with_settings_btn.png");

        // Top Bar profile menu & app "â‹¯" menu both expose Settings
        RECT mbtn = sv.menu_btn_rect();
        CHECK(!IsRectEmpty(&mbtn) && mbtn.top >= sv.top_bar_rect().top && mbtn.bottom <= sv.top_bar_rect().bottom);
        Action a;
        CHECK(sv.Click((mbtn.left + mbtn.right) / 2, (mbtn.top + mbtn.bottom) / 2, &a) && sv.menu_open());
        RECT mmr = sv.menu_rect();
        // the last row is "Your music stats", the one above it Settings
        CHECK(sv.Click((mmr.left + mmr.right) / 2, mmr.bottom - 6 - 17, &a));
        CHECK(a.type == Action::LoadStats && sv.page() == View::Page::Stats && !sv.menu_open());
        CHECK(sv.Click((mbtn.left + mbtn.right) / 2, (mbtn.top + mbtn.bottom) / 2, &a) && sv.menu_open());
        mmr = sv.menu_rect();
        CHECK(sv.Click((mmr.left + mmr.right) / 2, mmr.bottom - 6 - 17 - 34, &a));
        CHECK(a.type == Action::OpenSettings && sv.page() == View::Page::Settings);
        Render(sv, folder + L"\\settings.png");
        CHECK(sv.content_height() > 200);

        // Toggle crossfade
        RECT cfRc = sv.setting_crossfade_rect();
        CHECK(!IsRectEmpty(&cfRc));
        CHECK(sv.Click((cfRc.left + cfRc.right) / 2, (cfRc.top + cfRc.bottom) / 2, &a));
        CHECK(a.type == Action::ToggleCrossfade && !sv.settings().crossfade);

        // Toggle equalizer
        RECT eqRc = sv.setting_equalizer_rect();
        CHECK(!IsRectEmpty(&eqRc));
        CHECK(sv.Click((eqRc.left + eqRc.right) / 2, (eqRc.top + eqRc.bottom) / 2, &a));
        CHECK(a.type == Action::ToggleEqualizer && sv.settings().equalizer);

        // Toggle DJ (when ready vs when not ready)
        DjState notReady = sv.dj();
        notReady.ready = false;
        sv.SetDj(notReady);
        Render(sv, folder + L"\\settings_dj_busy.png");
        RECT djRc = sv.setting_dj_rect();
        CHECK(!IsRectEmpty(&djRc));
        CHECK(!sv.Click((djRc.left + djRc.right) / 2, (djRc.top + djRc.bottom) / 2, &a));
        CHECK(a.type == Action::None && !sv.dj().enabled);

        notReady.ready = true;
        sv.SetDj(notReady);
        Render(sv, folder + L"\\settings.png");
        djRc = sv.setting_dj_rect();
        CHECK(sv.Click((djRc.left + djRc.right) / 2, (djRc.top + djRc.bottom) / 2, &a));
        CHECK(a.type == Action::ToggleDj && sv.dj().enabled);

        // Toggle animations off and back on
        RECT animRc = sv.setting_animations_rect();
        CHECK(!IsRectEmpty(&animRc));
        CHECK(sv.Click((animRc.left + animRc.right) / 2, (animRc.top + animRc.bottom) / 2, &a));
        CHECK(a.type == Action::ToggleAnimations && !sv.settings().animations && !View::animations_enabled);
        Render(sv, folder + L"\\settings_toggled.png");
        animRc = sv.setting_animations_rect();
        CHECK(sv.Click((animRc.left + animRc.right) / 2, (animRc.top + animRc.bottom) / 2, &a));
        CHECK(a.type == Action::ToggleAnimations && sv.settings().animations && View::animations_enabled);
        View::animations_enabled = false;

        // Add folder button & Remove folder button
        RECT addDirRc = sv.setting_add_folder_rect();
        CHECK(!IsRectEmpty(&addDirRc));
        CHECK(sv.Click((addDirRc.left + addDirRc.right) / 2, (addDirRc.top + addDirRc.bottom) / 2, &a));
        CHECK(a.type == Action::AddMusicFolder);

        // Discord status switch
        RECT discordRc = sv.setting_discord_rect();
        CHECK(!IsRectEmpty(&discordRc));
        CHECK(sv.Click((discordRc.left + discordRc.right) / 2, (discordRc.top + discordRc.bottom) / 2, &a));
        CHECK(a.type == Action::ToggleDiscord && !sv.settings().discord);
        RECT onlineRc = sv.setting_online_rect();
        CHECK(sv.Click((onlineRc.left + onlineRc.right) / 2, (onlineRc.top + onlineRc.bottom) / 2, &a));
        CHECK(a.type == Action::ToggleOnline && !sv.settings().online);

        // The folder rows sit below the fold now: scroll down to them
        sv.MouseMove(500, 400);
        sv.Wheel(-600);
        Render(sv, folder + L"\\settings_folders.png");
        const auto& remRects = sv.setting_remove_folder_rects();
        CHECK(remRects.size() == 2);
        CHECK(sv.Click((remRects[0].left + remRects[0].right) / 2, (remRects[0].top + remRects[0].bottom) / 2, &a));
        CHECK(a.type == Action::RemoveMusicFolder && a.track == 0);
        CHECK(sv.settings().musicDirs.size() == 1 && sv.settings().musicDirs[0] == L"D:\\Flac");

        // As its own app, Midnight controls the sound settings directly
        SettingsState own = sv.settings();
        own.ownPlayer = true;
        own.equalizer = true;
        own.crossfade = true;
        own.bands = {6, 5, 4, 2, 0, 0, 0, 0, 0, 0};
        CHECK(sv.SetSettings(own) && !sv.SetSettings(own));
        sv.Wheel(4000);
        Render(sv, folder + L"\\settings_own_top.png");
        RECT fade = sv.setting_fade_rect();
        CHECK(sv.Click(fade.right - 1, (fade.top + fade.bottom) / 2, &a) && a.type == Action::ChangeSound);
        CHECK(sv.settings().crossfadeSeconds == 12.0);
        sv.MouseMove(fade.left, fade.top, &a);
        CHECK(a.type == Action::ChangeSound && sv.settings().crossfadeSeconds == 1.0);
        sv.MouseUp(fade.left, fade.top, &a);
        CHECK(!sv.dragging());
        auto openTab = [&](int tab) {
            sv.Wheel(4000);
            Render(sv, folder + L"\\settings_tab.png", W, 1100);
            const RECT r = sv.setting_tab_rect(tab);
            sv.Click((r.left + r.right) / 2, (r.top + r.bottom) / 2, &a);
            Render(sv, folder + (tab ? L"\\settings_dsp.png" : L"\\settings_general.png"), W, 1100);
        };
        openTab(1);
        RECT band = sv.setting_band_rect(9);
        {
            const int bx = (band.left + band.right) / 2, top = sv.setting_eq_graph_rect().top;
            sv.Click(bx, (band.top + band.bottom) / 2, &a);
            sv.MouseMove(bx, top, &a);
            CHECK(a.type == Action::ChangeSound);
            sv.MouseUp(bx, top, &a);
        }
        CHECK(sv.settings().bands[9] == 12.0f && sv.settings().bands[0] == 6.0f);
        CHECK(sv.settings().eqHz[9] == 16000.0f);  // a straight drag leaves the frequency alone
        {
            // Dragged sideways, the point moves along the curve; its width and shape follow the controls
            const RECT graph = sv.setting_eq_graph_rect();
            Render(sv, folder + L"\\settings_dsp_top.png", W, 1100);
            band = sv.setting_band_rect(9);
            sv.Click((band.left + band.right) / 2, (band.top + band.bottom) / 2, &a);
            sv.MouseMove((graph.left + graph.right) / 2, graph.top, &a);
            sv.MouseUp((graph.left + graph.right) / 2, graph.top, &a);
            CHECK(sv.settings().eqHz[9] > 550.0f && sv.settings().eqHz[9] < 720.0f);
            Render(sv, folder + L"\\settings_dsp_moved.png", W, 1100);
            const RECT wide = sv.setting_width_rect();
            sv.Click(wide.right - 1, (wide.top + wide.bottom) / 2, &a);
            sv.MouseUp(wide.right - 1, (wide.top + wide.bottom) / 2, &a);
            CHECK(sv.settings().eqQ[9] > 9.5f && sv.settings().eqQ[9] <= 10.0f);
            const RECT dither = sv.setting_dither_rect();
            CHECK(sv.settings().dither);
            sv.Click((dither.left + dither.right) / 2, (dither.top + dither.bottom) / 2, &a);
            SettingsState flipped = sv.settings();
            flipped.dither = true;
            flipped.eqHz = SettingsState{}.eqHz;
            flipped.eqQ = SettingsState{}.eqQ;
            CHECK(sv.SetSettings(flipped));
            Render(sv, folder + L"\\settings_dsp.png", W, 1100);
            // A click on empty graph adds a point under the pointer; it can be taken away again
            CHECK(IsRectEmpty(&sv.setting_remove_rect()));
            const int ax = graph.left + (graph.right - graph.left) * 3 / 4, ay = graph.top + (graph.bottom - graph.top) / 4;
            CHECK(sv.Click(ax, ay, &a) && a.type == Action::ChangeSound);
            sv.MouseUp(ax, ay, &a);
            CHECK(sv.settings().eqCount == 11 && sv.settings().bands[10] > 3.0f);
            Render(sv, folder + L"\\settings_dsp_added.png", W, 1100);
            const RECT dot = sv.setting_band_rect(10);
            CHECK(std::abs((dot.top + dot.bottom) / 2 - ay) <= 8);  // on the line, where the click was
            {
                // Let go, then grab the new dot again: it follows the pointer down and up
                const int dx = (dot.left + dot.right) / 2, dy = (dot.top + dot.bottom) / 2;
                const int low = graph.top + (graph.bottom - graph.top) * 3 / 4, high = graph.top + 2;
                CHECK(sv.Click(dx, dy, &a) && sv.dragging());
                sv.MouseMove(dx, low, &a);
                const float lower = sv.settings().bands[10];
                Render(sv, folder + L"\\settings_dsp_dragged.png", W, 1100);
                sv.MouseMove(dx, high, &a);
                const float higher = sv.settings().bands[10];
                sv.MouseUp(dx, high, &a);
                CHECK(lower < -3.0f && higher > 8.0f);
                Render(sv, folder + L"\\settings_dsp_added.png", W, 1100);
            }
            const RECT gone = sv.setting_remove_rect();
            CHECK(sv.Click((gone.left + gone.right) / 2, (gone.top + gone.bottom) / 2, &a) && a.type == Action::ChangeSound);
            CHECK(sv.settings().eqCount == 10 && sv.settings().bands[10] == 0.0f);
            Render(sv, folder + L"\\settings_dsp.png", W, 1100);
            band = sv.setting_band_rect(9);
        }
        openTab(0);
        {
            sv.Wheel(-20000);  // the colours are at the bottom of the page
            Render(sv, folder + L"\\settings_colors.png", W, 1500);
            const Theme before = sv.theme;
            const RECT wheel = sv.setting_color_rect(0);
            const int cx = (wheel.left + wheel.right) / 2, cy = (wheel.top + wheel.bottom) / 2;
            const int left = cx - (wheel.right - wheel.left) * 2 / 5;
            CHECK(sv.Click(left, cy, &a) && a.type == Action::ChangeTheme);
            sv.MouseUp(left, cy, &a);
            CHECK(sv.theme.accent.g > before.accent.g && sv.theme.accent.r < before.accent.r);  // left of the wheel is teal
            CHECK(sv.Click(cx, cy, &a));
            sv.MouseUp(cx, cy, &a);
            CHECK(sv.theme.accent.r == sv.theme.accent.g && sv.theme.accent.g == sv.theme.accent.b);  // middle: no colour
            CHECK(sv.Click(left, cy, &a));
            sv.MouseUp(left, cy, &a);
            Render(sv, folder + L"\\settings_colors_picked.png", W, 1500);
            const RECT reset = sv.setting_color_reset_rect();
            CHECK(sv.Click((reset.left + reset.right) / 2, (reset.top + reset.bottom) / 2, &a) && a.type == Action::ChangeTheme);
            CHECK(sv.theme.accent.r == before.accent.r);
            sv.Wheel(20000);  // back to the top for what follows
        }
        {
            Render(sv, folder + L"\\settings_exclusive_missing.png", W, 1100);
            const RECT row = sv.setting_exclusive_rect();
            const int x = (row.left + row.right) / 2, y = (row.top + row.bottom) / 2;
            CHECK(!IsRectEmpty(&row));
            sv.Click(x, y, &a);
            CHECK(!sv.settings().exclusive);
            SettingsState available = sv.settings();
            available.exclusiveAvailable = true;
            CHECK(sv.SetSettings(available));
            Render(sv, folder + L"\\settings_exclusive_available.png", W, 1100);
            CHECK(sv.Click(x, y, &a) && a.type == Action::ChangeSound && sv.settings().exclusive);
            SettingsState active = sv.settings();
            active.exclusiveActive = true;
            CHECK(sv.SetSettings(active));
            Render(sv, folder + L"\\settings_exclusive_active.png", W, 1100);
            RECT cf = sv.setting_crossfade_rect();
            sv.Click((cf.left + cf.right) / 2, (cf.top + cf.bottom) / 2, &a);
            CHECK(sv.settings().crossfade);
            openTab(1);
            sv.Click(band.left + 1, band.top + 10, &a);
            CHECK(!sv.dragging() && sv.settings().bands[9] == 12.0f);
            openTab(0);
            CHECK(sv.Click(x, y, &a) && a.type == Action::ChangeSound && !sv.settings().exclusive);
            CHECK(sv.SetSettings(available));
        }
        sv.Wheel(-4000);
        sv.Wheel(360);  // the colour picker is below these
        Render(sv, folder + L"\\settings_own_bottom.png");
        {
            // The visualizer's switch, in Midnight's own app
            RECT vr = sv.setting_visualizer_rect();
            CHECK(!IsRectEmpty(&vr));
            CHECK(sv.Click((vr.left + vr.right) / 2, (vr.top + vr.bottom) / 2, &a));
            CHECK(a.type == Action::ToggleVisualizer && !sv.settings().visualizer);
            Render(sv, folder + L"\\settings_own_visualizer.png");
            CHECK(GetFileAttributesW((folder + L"\\settings_own_visualizer.png").c_str()) != INVALID_FILE_ATTRIBUTES);
            vr = sv.setting_visualizer_rect();
            CHECK(sv.Click((vr.left + vr.right) / 2, (vr.top + vr.bottom) / 2, &a) && sv.settings().visualizer);
            // The sync slider moves the bars earlier or later in 10 ms steps, from -60 to +120
            // The Last.fm section made the page longer, so the slider is above the bottom now: scroll up to it
            Render(sv, folder + L"\\settings_own_sync.png");
            for (int i = 0; i < 20 && sv.setting_sync_rect().bottom > sv.main_rect().bottom; ++i) {
                sv.Wheel(120);
                Render(sv, folder + L"\\settings_own_sync.png");
            }
            for (int i = 0; i < 20 && sv.setting_sync_rect().top < sv.main_rect().top; ++i) {
                sv.Wheel(-60);
                Render(sv, folder + L"\\settings_own_sync.png");
            }
            RECT sync = sv.setting_sync_rect();
            CHECK(sync.top >= sv.main_rect().top && sync.bottom <= sv.main_rect().bottom);
            CHECK(!IsRectEmpty(&sync) && sv.settings().visualizerSync == 0);
            CHECK(sv.Click(sync.right - 1, (sync.top + sync.bottom) / 2, &a) && a.type == Action::ChangeSound);
            CHECK(sv.settings().visualizerSync == 120);
            sv.MouseMove(sync.left, sync.top, &a);
            CHECK(a.type == Action::ChangeSound && sv.settings().visualizerSync == -60);
            sv.MouseUp(sync.left, sync.top, &a);
            sv.MouseUp(0, 0, &a);
            SettingsState reset = sv.settings();
            reset.visualizerSync = 0;
            sv.SetSettings(reset);
            // Off, the sync has nothing to move
            SettingsState off = sv.settings();
            off.visualizer = false;
            sv.SetSettings(off);
            Render(sv, folder + L"\\settings_own_visualizer_off.png");
            CHECK(IsRectEmpty(&sv.setting_sync_rect()));
            off.visualizer = true;
            sv.SetSettings(off);
        }

        // The small visualizer stands on both ends of the seek bar, also in the smallest window, with ownPlayer on
        for (int width : {760, W}) {
            Render(sv, folder + L"\\spectrum.png", width, H);
            RECT left = sv.spectrum_left_rect(), right = sv.spectrum_right_rect(), seek = sv.seek_rect();
            CHECK(!IsRectEmpty(&left) && !IsRectEmpty(&seek) && left.left >= seek.left && right.right <= seek.right &&
                  left.right < right.left && left.bottom < seek.bottom && right.bottom == left.bottom);
        }
        View::Spectrum loud{};
        loud[0] = 1.0f;
        CHECK(sv.SetSpectrum(loud));
        int steps = 0;
        while (sv.SetSpectrum({}) && steps < 1000)
            ++steps;
        CHECK(steps > 20 && steps < 200);  // sinks back, then rests
        {
            // The bottom bars are drawn in the theme's steel blue, not the accent or any other colour
            Render(sv, folder + L"\\spectrum.png", W, H);
            View::Spectrum full{};
            full.fill(1.0f);
            sv.SetSpectrum(full);
            HDC dc = CreateCompatibleDC(nullptr);
            BITMAPINFO info{};
            info.bmiHeader = {sizeof(BITMAPINFOHEADER), W, -H, 1, 32, BI_RGB};
            void* bits = nullptr;
            HBITMAP bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
            HGDIOBJ old = SelectObject(dc, bitmap);
            sv.Paint(dc, W, H);
            sv.PaintSpectrum(dc);
            GdiFlush();
            const uint32_t steel = (uint32_t)sv.theme.bars.r << 16 | sv.theme.bars.g << 8 | sv.theme.bars.b;
            RECT bar = sv.spectrum_left_rect();
            int steelPixels = 0;
            for (int y = bar.top; y < bar.bottom; ++y)
                for (int x = bar.left; x < bar.right; ++x)
                    steelPixels += ((((uint32_t*)bits)[(size_t)y * W + x]) & 0xFFFFFF) == steel;
            CHECK(steelPixels > 20);
            CHECK(sv.theme.bars.r == 111 && sv.theme.bars.g == 134 && sv.theme.bars.b == 166);
            {
                // The seek ball, hovered near the start of a song, sits under the bars: they must not cut a box out of it
                sv.SetNowPlaying({L"C:\\Suite\\dolphins.flac", L"Dolphins in the Sky", L"Kingo Hamada", 1.0, 245.0, 0, 0.72f});
                sv.SetSpectrum(full);
                sv.Paint(dc, W, H);
                RECT seekRc = sv.seek_rect();
                const int ballX = seekRc.left + (int)((seekRc.right - seekRc.left) * (1.0 / 245.0));
                const int ballY = (seekRc.top + seekRc.bottom) / 2;
                Action hoverAction;
                sv.MouseMove(ballX, ballY, &hoverAction);
                sv.Paint(dc, W, H);
                sv.PaintSpectrum(dc);
                GdiFlush();
                const uint32_t ballColor = (uint32_t)sv.theme.text.r << 16 | sv.theme.text.g << 8 | sv.theme.text.b;
                int ballPixels = 0;
                for (int y = ballY - 5; y <= ballY + 5; ++y)
                    for (int x = ballX - 5; x <= ballX + 5; ++x)
                        ballPixels += ((((uint32_t*)bits)[(size_t)y * W + x]) & 0xFFFFFF) == ballColor;
                CHECK(ballPixels > 60);  // a 12 px ball is about 113 px; a box cut out of it leaves far fewer
                sv.MouseMove(0, 0, &hoverAction);
            }
            {
                // Music that only drives its bands to 0.6 still fills the bars: they are stretched to the recent loudest hit
                while (sv.SetSpectrum({}))
                    ;
                View::Spectrum music{};
                music.fill(0.6f);
                for (int i = 0; i < 100; ++i)
                    sv.SetSpectrum(music);
                sv.Paint(dc, W, H);
                sv.PaintSpectrum(dc);
                GdiFlush();
                int tallest = 0;
                for (int x = bar.left; x < bar.right; ++x) {
                    int rows = 0;
                    for (int y = bar.top; y < bar.bottom; ++y)
                        rows += ((((uint32_t*)bits)[(size_t)y * W + x]) & 0xFFFFFF) == steel;
                    tallest = std::max(tallest, rows);
                }
                CHECK(tallest >= (bar.bottom - bar.top) * 9 / 10);
                // and a song that really is quiet is not blown up past x1.6
                while (sv.SetSpectrum({}))
                    ;
                sv.SetSpectrum(View::Spectrum{});
                View::Spectrum faint{};
                faint.fill(0.1f);
                for (int i = 0; i < 100; ++i)
                    sv.SetSpectrum(faint);
                sv.Paint(dc, W, H);
                sv.PaintSpectrum(dc);
                GdiFlush();
                tallest = 0;
                for (int x = bar.left; x < bar.right; ++x) {
                    int rows = 0;
                    for (int y = bar.top; y < bar.bottom; ++y)
                        rows += ((((uint32_t*)bits)[(size_t)y * W + x]) & 0xFFFFFF) == steel;
                    tallest = std::max(tallest, rows);
                }
                CHECK(tallest <= (bar.bottom - bar.top) * 0.1 * 1.6 + 3);
                // A new hit pops above where a band has been sitting: the same level jumped to is taller than the level held
                auto tallestNow = [&]() {
                    sv.Paint(dc, W, H);
                    sv.PaintSpectrum(dc);
                    GdiFlush();
                    int best = 0;
                    for (int x = bar.left; x < bar.right; ++x) {
                        int rows = 0;
                        for (int y = bar.top; y < bar.bottom; ++y)
                            rows += ((((uint32_t*)bits)[(size_t)y * W + x]) & 0xFFFFFF) == steel;
                        best = std::max(best, rows);
                    }
                    return best;
                };
                View::Spectrum low{}, high{};
                low.fill(0.2f);
                high.fill(0.4f);
                while (sv.SetSpectrum({}))
                    ;
                for (int i = 0; i < 100; ++i)
                    sv.SetSpectrum(high);
                const int held = tallestNow();
                while (sv.SetSpectrum({}))
                    ;
                for (int i = 0; i < 100; ++i)
                    sv.SetSpectrum(low);
                sv.SetSpectrum(high);
                const int hit = tallestNow();
                CHECK(hit >= held + (bar.bottom - bar.top) / 8);
                // The bass is always louder than the top, but each band is brought up by its own loudest hit, so the top's bars
                // reach nearly as high
                while (sv.SetSpectrum({}))
                    ;
                View::Spectrum uneven{};
                for (int i = 0; i < 4; ++i)
                    uneven[i] = 0.8f;
                for (int i = 28; i < 32; ++i)
                    uneven[i] = 0.3f;
                for (int i = 0; i < 100; ++i)
                    sv.SetSpectrum(uneven);
                CHECK(sv.band_level(30) >= 0.65f * sv.band_level(1));
                CHECK(sv.band_level(1) <= 1.0f && sv.band_level(1) > 0.8f);
            }
            SelectObject(dc, old);
            DeleteObject(bitmap);
            DeleteDC(dc);
            while (sv.SetSpectrum({}))
                ;
        }

        // Its page is in the menu next to Settings
        RECT av = sv.avatar_rect();
        CHECK(sv.Click((av.left + av.right) / 2, (av.top + av.bottom) / 2, &a) && sv.menu_open());
        RECT mr = sv.menu_rect();
        CHECK(sv.Click((mr.left + mr.right) / 2, mr.top + 6 + 34 * 2 + 17, &a) && sv.page() == View::Page::Visualizer);
        sv.SetSpectrum(loud);
        Render(sv, folder + L"\\visualizer.png");
        CHECK(!IsRectEmpty(&sv.spectrum_page_rect()));
        {
            // The sync slider is on this page, under the picture, so the timing can be set while watching it
            RECT sync = sv.setting_sync_rect(), picture = sv.spectrum_page_rect();
            CHECK(!IsRectEmpty(&sync) && sync.top >= picture.bottom);
            SettingsState before = sv.settings();
            before.visualizerSync = 0;
            sv.SetSettings(before);
            CHECK(sv.Click(sync.right - 1, (sync.top + sync.bottom) / 2, &a) && a.type == Action::ChangeSound);
            CHECK(sv.settings().visualizerSync == 120);
            sv.MouseUp(sync.right - 1, (sync.top + sync.bottom) / 2, &a);
            before.visualizerSync = 0;
            sv.SetSettings(before);
            Render(sv, folder + L"\\visualizer.png");
        }
        {
            // A playlist opened from the library panel, and a search, stay in that panel: the visualizer page stays open
            View vz = sv;
            TrackItem song;
            song.title = L"Sexy Eyes";
            song.artist = L"Test Artist";
            song.path = L"C:\\music\\sexy.flac";
            vz.library.lists.push_back({L"Your songs", L"library", {song}});
            vz.library.lists.push_back({L"Side Playlist", L"user", {song}});
            Render(vz, folder + L"\\visualizer_side_before.png");
            RECT listRow{};
            for (const RECT& rr : vz.library_row_rects()) {
                View probe = vz;
                Action pa;
                bool dbgClick = probe.Click((rr.left + rr.right) / 2, (rr.top + rr.bottom) / 2, &pa);
                //printf("DBG row y=%d click=%d side=%d page=%d\n", (int)rr.top, dbgClick, probe.side_view_open(), (int)probe.page());
                if (dbgClick && probe.side_view_open()) {
                    Render(probe, folder + L"\\visualizer_side_probe.png");
                    RECT psb = probe.sidebar_rect();
                    if (probe.DoubleClick(psb.left + 100, psb.top + 12 + 44 + 28, &pa) && pa.type == Action::PlayTrack) {
                        listRow = rr;  // a playlist that has songs
                        break;
                    }
                }
            }
            CHECK(!IsRectEmpty(&listRow));
            CHECK(vz.Click((listRow.left + listRow.right) / 2, (listRow.top + listRow.bottom) / 2, &a));
            CHECK(vz.page() == View::Page::Visualizer && vz.side_view_open());
            Render(vz, folder + L"\\visualizer_side_list.png");
            RECT sb = vz.sidebar_rect();
            int rowX = sb.left + 100, rowY = sb.top + 12 + 44 + 28;
            Action played;
            CHECK(vz.DoubleClick(rowX, rowY, &played) && played.type == Action::PlayTrack);
            CHECK(vz.page() == View::Page::Visualizer);
            // The X in the panel's corner brings the library list back
            CHECK(vz.Click(sb.right - 28, sb.top + 28, &a));
            CHECK(!vz.side_view_open() && vz.page() == View::Page::Visualizer);
            Render(vz, folder + L"\\visualizer_side_closed.png");
            // A search fills the panel too, and its song plays on a double-click without opening an artist page
            vz.SetQuery(L"sexy");
            CHECK(vz.page() == View::Page::Visualizer && vz.side_view_open());
            Render(vz, folder + L"\\visualizer_side_search.png");
            Action found;
            CHECK(vz.DoubleClick(rowX, rowY, &found) && found.type == Action::PlayTrack);
            CHECK(vz.page() == View::Page::Visualizer);
            // Leaving the page drops the panel
            RECT home = vz.home_btn_rect();
            CHECK(vz.Click((home.left + home.right) / 2, (home.top + home.bottom) / 2, &a) && vz.page() == View::Page::Home);
            CHECK(!vz.side_view_open());
        }
        {
            // The picture handed in is shown, changes with each step, and goes on around an open menu without touching it
            uint32_t shade = 0x203040;
            auto draw = [&] {
                int pw = 0, ph = 0;
                uint32_t* picture = sv.PictureBuffer(pw, ph);
                CHECK(picture && pw >= 200 && ph > 200 && ph <= 1080);
                if (picture)
                    std::fill(picture, picture + (size_t)pw * ph, shade += 0x111111);
            };
            auto frame = [&](std::vector<uint32_t>& pixels) {
                HDC dc = CreateCompatibleDC(nullptr);
                BITMAPINFO info{};
                info.bmiHeader = {sizeof(BITMAPINFOHEADER), W, -H, 1, 32, BI_RGB};
                void* bits = nullptr;
                HBITMAP bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
                HGDIOBJ old = SelectObject(dc, bitmap);
                sv.Paint(dc, W, H);
                draw();
                sv.PaintSpectrum(dc);
                GdiFlush();
                pixels.assign((uint32_t*)bits, (uint32_t*)bits + (size_t)W * H);
                SelectObject(dc, old);
                DeleteObject(bitmap);
                DeleteDC(dc);
            };
            std::vector<uint32_t> one, two;
            RenderPixels(sv);
            RECT page = sv.spectrum_page_rect();
            frame(one);
            frame(two);
            int lit = 0, changed = 0;
            for (int y = page.top; y < page.bottom; ++y)
                for (int x = page.left; x < page.right; ++x) {
                    lit += (one[(size_t)y * W + x] & 0xFFFFFF) != 0;
                    changed += one[(size_t)y * W + x] != two[(size_t)y * W + x];
                }
            CHECK(lit > 500 && changed > 500);
            RECT button = sv.avatar_rect();
            CHECK(sv.Click((button.left + button.right) / 2, (button.top + button.bottom) / 2, &a) && sv.menu_open());
            Sleep(400);
            sv.Advance();
            RenderPixels(sv);
            HDC dc = CreateCompatibleDC(nullptr);
            BITMAPINFO info{};
            info.bmiHeader = {sizeof(BITMAPINFOHEADER), W, -H, 1, 32, BI_RGB};
            void* bits = nullptr;
            HBITMAP bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
            HGDIOBJ old = SelectObject(dc, bitmap);
            sv.Paint(dc, W, H);
            GdiFlush();
            one.assign((uint32_t*)bits, (uint32_t*)bits + (size_t)W * H);
            draw();
            sv.PaintSpectrum(dc);
            GdiFlush();
            two.assign((uint32_t*)bits, (uint32_t*)bits + (size_t)W * H);
            SelectObject(dc, old);
            DeleteObject(bitmap);
            DeleteDC(dc);
            RECT menu = sv.menu_rect();
            int around = 0, over = 0;
            for (int y = page.top; y < page.bottom; ++y)
                for (int x = page.left; x < page.right; ++x) {
                    bool differs = one[(size_t)y * W + x] != two[(size_t)y * W + x];
                    if (x >= menu.left && x < menu.right && y >= menu.top && y < menu.bottom)
                        over += differs;
                    else
                        around += differs;
                }
            CHECK(around > 500);
            CHECK(over == 0);
            sv.Click(page.left + 2, page.bottom - 2, &a);
            CHECK(!sv.menu_open());
            Render(sv, folder + L"\\visualizer.png", 1280, 800);
        }
        {
            // Midnight's own picture: a tunnel of rings that goes with the song's tempo, and nothing flashes
            CHECK(!sv.library.lists.empty() && !sv.library.lists[0].tracks.empty());
            Library plain = sv.library;
            NowPlaying playing;
            playing.path = sv.library.lists[0].tracks[0].path;
            playing.title = L"Tunnel";
            playing.state = 2;
            sv.SetNowPlaying(playing);
            RenderPixels(sv);
            static ULONGLONG fakeNow = 1000;
            auto realClock = View::clock;
            View::clock = [] { return fakeNow; };
            int w = 0, h = 0;
            uint32_t* picture = sv.PictureBuffer(w, h);
            CHECK(picture != nullptr);
            auto linear = [](int v) {
                double c = v / 255.0;
                return c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4);
            };
            auto frame = [&] {
                fakeNow += 33;
                sv.DrawTunnel();
                return std::vector<uint32_t>(picture, picture + (picture ? (size_t)w * h : 0));
            };
            sv.SetSpectrum(View::Spectrum{});
            // how much light each part of the picture has, as 4x4 tiles
            auto tilesOf = [&](const std::vector<uint32_t>& shown) {
                std::vector<double> tiles(16);
                for (int y = 0; y < h; ++y)
                    for (int x = 0; x < w; ++x) {
                        uint32_t p = shown[(size_t)y * w + x];
                        tiles[std::min(3, y * 4 / h) * 4 + std::min(3, x * 4 / w)] +=
                            (0.2126 * linear(p >> 16 & 255) + 0.7152 * linear(p >> 8 & 255) + 0.0722 * linear(p & 255)) /
                            ((double)(w / 4) * (h / 4));
                    }
                return tiles;
            };
            // It stays where it is: the same moment gives the same picture, and a second later it has only turned a little
            {
                const auto first = frame();
                CHECK(std::any_of(first.begin(), first.end(), [](uint32_t p) { return (p & 0xFFFFFF) != 0; }));
                sv.DrawTunnel();
                const std::vector<uint32_t> again(picture, picture + (size_t)w * h);
                CHECK(again == first);
                for (int i = 0; i < 30; ++i)
                    frame();
                const auto later = frame();
                CHECK(later != first);
                const auto a0 = tilesOf(first), a1 = tilesOf(later);
                double most = 0;
                for (int tile = 0; tile < 16; ++tile)
                    most = std::max(most, std::fabs(a0[tile] - a1[tile]));
                printf("tunnel after a second of silence: largest change=%.3f\n", most);
                CHECK(most < 0.05);
            }
            // The far rings follow the bass, the near ones the top: a bass tone adds to the middle of the picture and a high
            // tone adds to the outside
            {
                const double reach = std::min(w, h) * 0.5;
                auto inked = [&](int from, int to, long long& inside, long long& outside) {
                    View::Spectrum tone{};
                    for (int i = from; i < to; ++i)
                        tone[i] = 1.0f;
                    for (int i = 0; i < 40; ++i)
                        sv.SetSpectrum(View::Spectrum{});
                    sv.SetSpectrum(tone);
                    inside = outside = 0;
                    frame();
                    for (int y = 0; y < h; ++y)
                        for (int x = 0; x < w; ++x) {
                            const double d = std::hypot(x - w * 0.5, y - h * 0.5);
                            const bool lit = (picture[(size_t)y * w + x] & 0xFFFFFF) != 0;
                            inside += lit && d < reach / 7.0;
                            outside += lit && d >= reach / 3.0;
                        }
                };
                long long quietIn = 0, quietOut = 0, bassIn = 0, bassOut = 0, highIn = 0, highOut = 0, midIn = 0, midOut = 0;
                inked(0, 0, quietIn, quietOut);
                inked(0, 8, bassIn, bassOut);
                inked(8, 20, midIn, midOut);
                inked(20, 32, highIn, highOut);
                printf("tunnel ink inside/outside: quiet %lld/%lld bass %lld/%lld mids %lld/%lld highs %lld/%lld\n", quietIn,
                       quietOut, bassIn, bassOut, midIn, midOut, highIn, highOut);
                CHECK(bassIn > quietIn + 50);
                CHECK(highOut > quietOut + 500);
                CHECK(midIn + midOut > quietIn + quietOut + 100);
                CHECK(highIn <= quietIn + 100);  // the top of the sound only swells the small squares there
            }
            // Hits move the blocks but nothing flashes
            {
                double swing = 0;
                std::vector<double> before;
                View::Spectrum loud{};
                loud.fill(1.0f);
                for (int step = 0; picture && step < 240; ++step) {
                    sv.SetSpectrum(step % 12 < 3 ? loud : View::Spectrum{});
                    const auto tiles = tilesOf(frame());
                    for (int tile = 0; !before.empty() && tile < 16; ++tile)
                        swing = std::max(swing, std::fabs(tiles[tile] - before[tile]));
                    before = tiles;
                }
                printf("tunnel at hits: largest jump=%.3f\n", swing);
                CHECK(swing > 0 && swing < 0.1);
                sv.SetSpectrum(View::Spectrum{});
                for (int i = 0; i < 60; ++i)
                    frame();
            }
            for (int i = 0; i < 47; ++i)
                frame();
            Render(sv, folder + L"\\cover.png", 1280, 800);
            View::clock = realClock;
            sv.library = plain;

            // The Home button leaves the page, and the switch in Settings turns it all off
            RECT home = sv.home_btn_rect();
            CHECK(sv.Click((home.left + home.right) / 2, (home.top + home.bottom) / 2, &a) && sv.page() == View::Page::Home);
        }
        {
            SettingsState off = sv.settings();
            off.visualizer = false;
            CHECK(sv.SetSettings(off));
            RECT button = sv.avatar_rect();
            RenderPixels(sv);
            button = sv.avatar_rect();
            CHECK(sv.Click((button.left + button.right) / 2, (button.top + button.bottom) / 2, &a) && sv.menu_open());
            RECT menu = sv.menu_rect();
            CHECK(sv.Click((menu.left + menu.right) / 2, menu.top + 6 + 34 * 2 + 17, &a) && sv.page() == View::Page::Visualizer);
            Render(sv, folder + L"\\visualizer-off.png");
            int w = 0, h = 0;
            CHECK(sv.PictureBuffer(w, h) == nullptr);
            CHECK(IsRectEmpty(&sv.spectrum_left_rect()) && IsRectEmpty(&sv.spectrum_right_rect()));
            off.visualizer = true;
            sv.SetSettings(off);
        }
        own.ownPlayer = false;
        sv.SetSettings(own);
        Render(sv, folder + L"\\spectrum.png");
        CHECK(IsRectEmpty(&sv.spectrum_left_rect()));

        // Home's "Sync phone" starts syncing and shows the code
        View pv;
        pv.library = sv.library;
        Render(pv, folder + L"\\spectrum.png");
        // Home's "Add music" menu holds Add songs, Add folder and Rescan; Rescan is greyed out while it is scanning
        for (bool scanning : {false, true}) {
            pv.scanning = scanning;
            Render(pv, folder + L"\\rescan.png");
            const RECT add = pv.home_add_rect();
            CHECK(!IsRectEmpty(&add) && add.left > pv.phone_sync_btn_rect().right);
            CHECK(IsRectEmpty(&pv.add_songs_rect()) && IsRectEmpty(&pv.add_folder_rect()));
            CHECK(pv.Click((add.left + add.right) / 2, (add.top + add.bottom) / 2, &a) && pv.menu_open());
            Render(pv, folder + L"\\home_add_menu.png");
            const RECT m = pv.menu_rect();
            a = {};
            pv.Click((m.left + m.right) / 2, m.top + (m.bottom - m.top - 3 * 34) / 2 + 2 * 34 + 17, &a);
            CHECK(scanning ? a.type == Action::None : a.type == Action::RescanMusic && !pv.menu_open());
            CHECK(pv.page() == View::Page::Home);
            pv.KeyDown(VK_ESCAPE, &a);
        }
        pv.scanning = false;
        RECT sync = pv.phone_sync_btn_rect();
        CHECK(pv.Click((sync.left + sync.right) / 2, (sync.top + sync.bottom) / 2, &a));
        CHECK(a.type == Action::StartPhoneSync && pv.page() == View::Page::PhoneSync);
        for (auto step : {PhoneSyncState::Starting, PhoneSyncState::Ready, PhoneSyncState::Done, PhoneSyncState::Stopped, PhoneSyncState::Failed}) {
            pv.phone_sync = {step, L"K7QM3XPA2B"};
            Render(pv, folder + L"\\phone_sync.png");
            RECT again = pv.phone_sync_action_rect();
            CHECK(!!IsRectEmpty(&again) == (step == PhoneSyncState::Starting || step == PhoneSyncState::Ready));
        }
    }

    // Listening stats uses the all-time play count even when the selected period has very few plays.
    {
        View sv;
        RenderPixels(sv);
        // there is no stats button in the top bar; the "..." menu opens it
        CHECK(IsRectEmpty(&sv.stats_btn_rect()));
        const auto center = [](RECT r) { return POINT{(r.left + r.right) / 2, (r.top + r.bottom) / 2}; };
        Action action;
        POINT p = center(sv.menu_btn_rect());
        CHECK(sv.Click(p.x, p.y, &action) && sv.menu_open());
        const RECT statsMenu = sv.menu_rect();
        CHECK(sv.Click((statsMenu.left + statsMenu.right) / 2, statsMenu.bottom - 6 - 17, &action) &&
              sv.page() == View::Page::Stats && action.type == Action::LoadStats);
        CHECK(sv.stats_period() == 0);

        const std::string rows = "artist\t2\tM\xc3\xad" "ra Vale\r\nsong\t2\tSlow Rain\r\ngenre\t2\tambient\r\n";
        CHECK(!ParseListeningStats("summary\t10\tbad\t2\t1\t1\n", sv.stats));
        CHECK(!ParseListeningStats("summary\t10\t72.5\t2\t1\t1\nartist\t2\t\n", sv.stats));
        CHECK(ParseListeningStats("summary\t9\t72.5\t2\t1\t1\r\n" + rows, sv.stats));
        CHECK(sv.stats.step == ListeningStats::Ready && sv.stats.allPlays == 9 && sv.stats.minutes == 72.5);
        CHECK(sv.stats.rankings[0].size() == 1 && sv.stats.rankings[0][0].name == L"M\u00edra Vale");
        auto empty = RenderPixels(sv);
        CHECK(!IsRectEmpty(&sv.stats_empty_rect()));
        sv.stats.rankings = {};
        CHECK(empty == RenderPixels(sv));
        Render(sv, folder + L"\\stats_empty.png");

        CHECK(ParseListeningStats("summary\t10\t72.5\t2\t1\t1\n" + rows, sv.stats));
        auto ranked = RenderPixels(sv);
        CHECK(IsRectEmpty(&sv.stats_empty_rect()));
        sv.stats.rankings = {};
        CHECK(ranked != RenderPixels(sv));
        CHECK(ParseListeningStats("summary\t10\t72.5\t2\t1\t1\n" + rows, sv.stats));
        Render(sv, folder + L"\\stats_week.png");

        for (int period : {1, 2, 3, 0}) {
            p = center(sv.stats_tab_rects()[period]);
            CHECK(sv.Click(p.x, p.y, &action) && action.type == Action::LoadStats);
            CHECK(sv.page() == View::Page::Stats && sv.stats_period() == period && sv.stats.step == ListeningStats::Loading);
            CHECK(ParseListeningStats("summary\t10\t0.0\t0\t1\t0\n", sv.stats));
            RenderPixels(sv);
            CHECK(IsRectEmpty(&sv.stats_empty_rect()));
        }
        p = center(sv.stats_tab_rects()[0]);
        CHECK(sv.Click(p.x, p.y, &action) && action.type == Action::None);
        p = center(sv.back_btn_rect());
        CHECK(sv.Click(p.x, p.y, &action) && sv.page() == View::Page::Home);
        RenderPixels(sv);
        p = center(sv.forward_btn_rect());
        CHECK(sv.Click(p.x, p.y, &action) && sv.page() == View::Page::Stats);
    }

    // Add songs / Add folder feature: extension filtering, recursive folder walk, persistence, Home/Library/Playlist buttons
    {
        CHECK(IsSupportedAudioFile(L"song.mp3"));
        CHECK(IsSupportedAudioFile(L"C:\\Music\\Track.FLAC"));
        CHECK(IsSupportedAudioFile(L"a.m4a") && IsSupportedAudioFile(L"a.wav") && IsSupportedAudioFile(L"a.ogg"));
        CHECK(IsSupportedAudioFile(L"a.opus") && IsSupportedAudioFile(L"a.aac") && IsSupportedAudioFile(L"a.wma"));
        CHECK(!IsSupportedAudioFile(L"notes.txt") && !IsSupportedAudioFile(L"cover.png") && !IsSupportedAudioFile(L"noext"));

        TrackItem fromPath = TrackFromPath(L"C:\\Music\\01 - Midnight Groove.flac");
        CHECK(fromPath.path == L"C:\\Music\\01 - Midnight Groove.flac");
        CHECK(fromPath.title == L"01 - Midnight Groove");

        // Temp folder tree with audio, nested audio, and non-audio files
        std::wstring dropRoot = folder + L"\\drop_test";
        std::wstring subDir = dropRoot + L"\\sub";
        CreateDirectoryW(dropRoot.c_str(), nullptr);
        CreateDirectoryW(subDir.c_str(), nullptr);
        auto touch = [](const std::wstring& p) {
            HANDLE h = CreateFileW(p.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (h != INVALID_HANDLE_VALUE)
                CloseHandle(h);
        };
        std::wstring f1 = dropRoot + L"\\one.mp3";
        std::wstring f2 = dropRoot + L"\\readme.txt";
        std::wstring f3 = subDir + L"\\two.opus";
        std::wstring f4 = subDir + L"\\cover.jpg";
        touch(f1);
        touch(f2);
        touch(f3);
        touch(f4);
        std::vector<std::wstring> collected = CollectAudioFilesFromPaths({f1, dropRoot, dropRoot + L"\\ONE.MP3"});
        CHECK(collected.size() == 2);
        CHECK(EqualsPathIgnoreCase(collected[0], f1));
        CHECK(EqualsPathIgnoreCase(collected[1], f3));
        CHECK(CollectAudioFilesFromPaths({dropRoot, subDir + L"\\..\\", dropRoot + L"/one.mp3"}).size() == 2);

        // added_songs.tsv persistence round-trip
        std::wstring addedPath = folder + L"\\added_songs.tsv";
        DeleteFileW(addedPath.c_str());
        std::vector<TrackItem> toSave = {fromPath, TrackFromPath(f3)};
        CHECK(SaveAddedSongsFile(addedPath, toSave));
        std::vector<TrackItem> loadedAdded;
        CHECK(LoadAddedSongsFile(addedPath, loadedAdded));
        CHECK(loadedAdded.size() == 2 && loadedAdded[0].title == L"01 - Midnight Groove" && loadedAdded[1].path == f3);

        // Home's "Add music" menu: Add songs, then Add folder
        View av;
        CHECK(ParseHome(kHome, av.library));
        Action a;
        for (int row = 0; row < 2; ++row) {
            Render(av, folder + L"\\home_with_add.png");
            const RECT add = av.home_add_rect();
            CHECK(av.Click((add.left + add.right) / 2, (add.top + add.bottom) / 2, &a) && av.menu_open());
            Render(av, folder + L"\\home_add_menu.png");
            const RECT m = av.menu_rect();
            CHECK(av.Click((m.left + m.right) / 2, m.top + (m.bottom - m.top - 3 * 34) / 2 + row * 34 + 17, &a));
            CHECK(a.type == (row == 0 ? Action::AddSongs : Action::AddSongsFolder) && !av.menu_open());
            CHECK(a.list == av.LibraryListIndex() || av.LibraryListIndex() < 0);
            av.library = Library{};
            CHECK(ParseHome(kHome, av.library));
        }

        // Clicking Your songs even when initially missing creates library list and shows Add buttons
        CHECK(av.LibraryListIndex() == -1);
        RECT avSongs = av.library_songs_rect();
        CHECK(!IsRectEmpty(&avSongs));
        CHECK(av.Click((avSongs.left + avSongs.right) / 2, (avSongs.top + avSongs.bottom) / 2, &a));
        int libIdx = av.LibraryListIndex();
        CHECK(libIdx >= 0 && av.page() == View::Page::Playlist && av.current_list() == libIdx);
        Render(av, folder + L"\\library_empty_add.png");
        RECT lSongs = av.add_songs_rect();
        RECT lFolder = av.add_folder_rect();
        CHECK(!IsRectEmpty(&lSongs) && !IsRectEmpty(&lFolder));
        CHECK(av.Click((lSongs.left + lSongs.right) / 2, (lSongs.top + lSongs.bottom) / 2, &a));
        CHECK(a.type == Action::AddSongs && a.list == libIdx);
        CHECK(av.Click((lFolder.left + lFolder.right) / 2, (lFolder.top + lFolder.bottom) / 2, &a));
        CHECK(a.type == Action::AddSongsFolder && a.list == libIdx);

        // Adding tracks updates list (deduplicating case-insensitively) and refreshes view
        CHECK(av.AddTracksToPlaylist(libIdx, {fromPath, TrackFromPath(f3), TrackFromPath(L"c:\\music\\01 - midnight groove.flac")}) == 2);
        CHECK(av.library.lists[libIdx].tracks.size() == 2);
        CHECK(av.AddTracksToPlaylist(libIdx, {TrackFromPath(subDir + L"\\..\\sub/two.opus")}) == 0);
        Render(av, folder + L"\\library_after_add.png");

        // User playlist also exposes Add songs / Add folder buttons
        RECT avCreate = av.library_create_rect();
        CHECK(!IsRectEmpty(&avCreate));
        CHECK(av.Click((avCreate.left + avCreate.right) / 2, (avCreate.top + avCreate.bottom) / 2, &a) && a.type == Action::NewPlaylist);
        int userIdx = av.current_list();
        Render(av, folder + L"\\user_playlist_add.png");
        RECT uSongs = av.add_songs_rect();
        CHECK(!IsRectEmpty(&uSongs));
        CHECK(av.Click((uSongs.left + uSongs.right) / 2, (uSongs.top + uSongs.bottom) / 2, &a));
        CHECK(a.type == Action::AddSongs && a.list == userIdx);
    }

    // Lyrics: LRC/plain parser, source priority, UI toggle/close, 4s wheel pause, animations, culling, click-to-seek, lyrics.png
    {
        auto writeUtf8 = [](const std::wstring& path, const std::string& bytes) {
            std::ofstream f(path, std::ios::binary | std::ios::trunc);
            f.write(bytes.data(), (std::streamsize)bytes.size());
        };

        // Parser: timestamps (1/2/3 frac digits & 3-digit min), BOM, metadata ignored, multiple tags sorted, offset +/-, gaps > 8s, malformed lines
        {
            const std::string lrc =
                "\xEF\xBB\xBF"
                "[ar:Dr. Hook]\r\n"
                "[ti:Test Song]\r\n"
                "[length:04:00]\r\n"
                "[offset:+500]\r\n"
                "plain line without tag\r\n"
                "[99:75.00]invalid seconds\r\n"
                "[ab:cd.ef]not numbers\r\n"
                "[00:10.1234]too many fraction digits\r\n"
                "[]empty tag\r\n"
                "[00:]missing seconds\r\n"
                "[:10.00]missing minutes\r\n"
                "[00:05.5][00:35.00]Chorus line\r\n"
                "[00:10.00]Second line\r\n"
                "[00:14.00]   \r\n"
                "[00:18.00]Short gap stripped\r\n"
                "[00:20.00]\r\n"
                "[00:32.00]After eight second empty gap\r\n"
                "[00:48.00]After direct ten second gap\r\n"
                "[00:54.00]Caf\xC3\xA9 lights\r\n"
                "[00:58.00]\r\n";
            LyricsData parsed;
            CHECK(ParseLrc(lrc, parsed));
            CHECK(!parsed.plain);
            // Expected chronological entries with +500ms offset:
            // 6000: Chorus line
            // 10500: Second line
            // 14500 empty -> next 18500 (gap 4s <= 8s -> stripped)
            // 18500: Short gap stripped
            // 20500 empty -> next 32500 (gap 12s > 8s -> dots at 20500)
            // 32500: After eight second empty gap
            // 35500: Chorus line
            // 35500 -> 48500 (direct gap 13s > 8s -> dots inserted between)
            // 48500: After direct ten second gap
            // 54500: CafÃ© lights (trailing empty stripped)
            CHECK(parsed.lines.size() == 9);
            if (parsed.lines.size() == 9) {
                CHECK(parsed.lines[0].timeMs == 6000 && parsed.lines[0].text == L"Chorus line");
                CHECK(parsed.lines[1].timeMs == 10500 && parsed.lines[1].text == L"Second line");
                CHECK(parsed.lines[2].timeMs == 18500 && parsed.lines[2].text == L"Short gap stripped");
                CHECK(parsed.lines[3].timeMs == 20500 && parsed.lines[3].text == kLyricsGap);
                CHECK(parsed.lines[4].timeMs == 32500 && parsed.lines[4].text == L"After eight second empty gap");
                CHECK(parsed.lines[5].timeMs == 35500 && parsed.lines[5].text == L"Chorus line");
                CHECK(parsed.lines[6].text == kLyricsGap && parsed.lines[6].timeMs > 35500 && parsed.lines[6].timeMs < 48500);
                CHECK(parsed.lines[7].timeMs == 48500 && parsed.lines[7].text == L"After direct ten second gap");
                CHECK(parsed.lines[8].timeMs == 54500 && parsed.lines[8].text == L"Caf\u00e9 lights");
            }

            // Negative offset clamps at 0ms and keeps exact ms when >= 0
            LyricsData neg;
            CHECK(ParseLrc("[offset:-2000]\n[00:01.00]Early\n[00:05.25]Later\n", neg));
            CHECK(neg.lines.size() == 2);
            if (neg.lines.size() == 2) {
                CHECK(neg.lines[0].timeMs == 0 && neg.lines[0].text == L"Early");
                CHECK(neg.lines[1].timeMs == 3250 && neg.lines[1].text == L"Later");
            }

            // 3-digit minutes check
            LyricsData longMin;
            CHECK(ParseLrc("[105:03]Long track\n", longMin));
            CHECK(longMin.lines.size() == 1 && longMin.lines[0].timeMs == 6303000);

            // LRC with no valid timestamped lines fails
            LyricsData bad;
            CHECK(!ParseLrc("[ar:Nobody]\nJust plain words\n[99:99.00]Bad\n", bad));

            // Plain text parser
            LyricsData plain;
            CHECK(ParsePlainLyrics("\xEF\xBB\xBF\n  \nFirst verse\r\nSecond line\n\nChorus\n\n\n", plain));
            CHECK(plain.plain);
            CHECK(plain.lines.size() == 4);
            if (plain.lines.size() == 4) {
                CHECK(plain.lines[0].text == L"First verse");
                CHECK(plain.lines[1].text == L"Second line");
                CHECK(plain.lines[2].text.empty());
                CHECK(plain.lines[3].text == L"Chorus");
            }
            LyricsData emptyPlain;
            CHECK(!ParsePlainLyrics("   \r\n\t\n", emptyPlain));
        }

        // Source priority: (a) song.lrc -> (b) song.txt -> (c) dataDir\lyrics\index.tsv
        std::wstring lyrRoot = folder + L"\\lyr_test";
        std::wstring lyrCacheDir = lyrRoot + L"\\lyrics";
        CreateDirectoryW(lyrRoot.c_str(), nullptr);
        CreateDirectoryW(lyrCacheDir.c_str(), nullptr);
        std::wstring songFile = lyrRoot + L"\\night_drive.flac";
        std::wstring sidecarLrc = lyrRoot + L"\\night_drive.lrc";
        std::wstring sidecarTxt = lyrRoot + L"\\night_drive.txt";
        std::wstring cachedLrc = lyrCacheDir + L"\\cached_song.lrc";
        std::wstring cachedTxt = lyrCacheDir + L"\\cached_plain.txt";
        std::wstring indexPath = lyrCacheDir + L"\\index.tsv";
        DeleteFileW(sidecarLrc.c_str());
        DeleteFileW(sidecarTxt.c_str());
        DeleteFileW(indexPath.c_str());
        writeUtf8(songFile, "audio");
        writeUtf8(sidecarLrc, "[00:05.00]From sidecar LRC\n");
        writeUtf8(sidecarTxt, "From sidecar TXT\n");
        writeUtf8(cachedLrc, "[00:07.00]From cache LRC\n");
        writeUtf8(cachedTxt, "From cache TXT\n");
        {
            auto wideToUtf8 = [](const std::wstring& s) {
                int n = WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0, nullptr, nullptr);
                std::string out(n, '\0');
                WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), &out[0], n, nullptr, nullptr);
                return out;
            };
            std::wstring upperSong = songFile;
            for (auto& ch : upperSong)
                ch = (wchar_t)towupper(ch);
            writeUtf8(indexPath, wideToUtf8(upperSong + L"\t" + cachedLrc) + "\n");

            LyricsData resolved;
            CHECK(ResolveLyricsForSong(songFile, lyrRoot, resolved));
            CHECK(!resolved.plain && resolved.lines.size() == 1 && resolved.lines[0].text == L"From sidecar LRC");

            DeleteFileW(sidecarLrc.c_str());
            CHECK(ResolveLyricsForSong(songFile, lyrRoot, resolved));
            CHECK(resolved.plain && resolved.lines.size() == 1 && resolved.lines[0].text == L"From sidecar TXT");

            DeleteFileW(sidecarTxt.c_str());
            CHECK(ResolveLyricsForSong(songFile, lyrRoot, resolved));
            CHECK(!resolved.plain && resolved.lines.size() == 1 && resolved.lines[0].text == L"From cache LRC");

            writeUtf8(indexPath, wideToUtf8(upperSong + L"\t" + cachedTxt) + "\n");
            CHECK(ResolveLyricsForSong(songFile, lyrRoot, resolved));
            CHECK(resolved.plain && resolved.lines.size() == 1 && resolved.lines[0].text == L"From cache TXT");

            // The data folder moved: the index still names the old folder, the file is found by its name here
            writeUtf8(indexPath, wideToUtf8(upperSong + L"\tC:\\gone-folder\\lyrics\\cached_plain.txt") + "\n");
            CHECK(ResolveLyricsForSong(songFile, lyrRoot, resolved));
            CHECK(resolved.plain && resolved.lines.size() == 1 && resolved.lines[0].text == L"From cache TXT");

            DeleteFileW(indexPath.c_str());
            CHECK(!ResolveLyricsForSong(songFile, lyrRoot, resolved));
        }

        // UI flow: button next to Now Playing toggle, open/close (Escape, back, button), NowView dismissal,
        // empty state, plain lyrics, synced lyrics render + click-to-seek + culling + 4s wheel pause + animation + caching
        View lv;
        CHECK(ParseHome(kHome, lv.library));
        lv.SetLyricsDir(lyrRoot);
        View::animations_enabled = false;

        // Render empty state ("No lyrics for this song yet")
        std::wstring missingSong = lyrRoot + L"\\no_lyrics.flac";
        lv.SetNowPlaying({missingSong, L"Late Night Highway", L"Mira Vale", 12.0, 210.0, 2, 0.7f});
        Render(lv, folder + L"\\lyrics_bar.png");
        RECT lyrBtn = lv.lyrics_btn_rect();
        RECT qBtn = lv.queue_btn_rect();
        RECT devBtnBar = lv.device_btn_rect();
        RECT nvBtn = lv.now_view_btn_rect();
        CHECK(!IsRectEmpty(&lyrBtn) && !IsRectEmpty(&qBtn) && !IsRectEmpty(&devBtnBar) && !IsRectEmpty(&nvBtn));
        CHECK(lyrBtn.right < qBtn.left && qBtn.right < devBtnBar.left && devBtnBar.right < nvBtn.left);
        CHECK(lyrBtn.top >= lv.now_bar_rect().top && lyrBtn.bottom <= lv.now_bar_rect().bottom);

        // The lyrics view takes over the workspace while keeping playback controls available.
        Action act;
        CHECK(lv.Click((lyrBtn.left + lyrBtn.right) / 2, (lyrBtn.top + lyrBtn.bottom) / 2, &act));
        CHECK(act.type == Action::ToggleLyrics && lv.lyrics_open() && lv.page() == View::Page::Home);
        CHECK(!lv.has_lyrics() && lv.NeedsLyricsPoll());
        Render(lv, folder + L"\\lyrics_empty.png");
        CHECK(lv.lyrics_panel_rect().left < lv.main_rect().left);
        CHECK(lv.lyrics_panel_rect().right == lv.now_bar_rect().right);
        CHECK(lv.lyrics_panel_rect().bottom <= lv.now_bar_rect().top);
        lv.MouseMove(lv.lyrics_area_rect().left + 20, lv.lyrics_area_rect().top + 20);
        CHECK(lv.lyrics_line_rects().empty() && !lv.Wheel(-240));

        // Late index.tsv write is picked up by RefreshLyrics()
        {
            auto wideToUtf8 = [](const std::wstring& s) {
                int n = WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0, nullptr, nullptr);
                std::string out(n, '\0');
                WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), &out[0], n, nullptr, nullptr);
                return out;
            };
            writeUtf8(indexPath, wideToUtf8(missingSong + L"\t" + cachedTxt) + "\n");
            CHECK(lv.RefreshLyrics());
            CHECK(lv.has_lyrics() && lv.lyrics().plain && !lv.NeedsLyricsPoll());
            // Cached by path: deleting index.tsv does not drop cached lyrics on paint or re-open
            DeleteFileW(indexPath.c_str());
            Render(lv, folder + L"\\lyrics_plain.png");
            CHECK(lv.has_lyrics());
        }

        // Plain lyrics: wheel scrolls, clicking a line does NOT seek
        {
            std::wstring plainSong = lyrRoot + L"\\plain_long.flac";
            std::string manyPlain =
                "City lights blur through the passenger glass\n"
                "Reflections fade as we pass\n"
                "Radio humming an old coastal tune\n"
                "Drifting away underneath a pale moon\n"
                "Every highway sign starts to glow in the rain\n"
                "Washing the static right out of my brain\n"
                "The road runs quiet as we turn toward the coast\n"
                "The waves keep time with the song we know most\n";
            for (int i = 9; i <= 30; ++i)
                manyPlain += "Plain lyric line number " + std::to_string(i) + "\n";
            writeUtf8(lyrRoot + L"\\plain_long.txt", manyPlain);
            lv.SetNowPlaying({plainSong, L"Plain Song", L"Artist", 5.0, 180.0, 2, 0.7f});
            Render(lv, folder + L"\\lyrics_fullscreen_plain.png", 1280, 780);
            CHECK(lv.has_lyrics() && lv.lyrics().plain);
            {
                RECT lar = lv.lyrics_area_rect();
                lv.MouseMove((lar.left + lar.right) / 2, (lar.top + lar.bottom) / 2);
            }
            CHECK(lv.Wheel(-240));
            CHECK(lv.lyrics_scroll() > 0);
            const auto& prects = lv.lyrics_line_rects();
            CHECK(prects.size() == 30);
            Action pClick;
            for (const RECT& r : prects) {
                if (!IsRectEmpty(&r)) {
                    lv.Click((r.left + r.right) / 2, (r.top + r.bottom) / 2, &pClick);
                    CHECK(pClick.type == Action::None);
                    break;
                }
            }
        }

        // Escape and both visible exit controls restore the page and its right panel.
        CHECK(lv.KeyDown(VK_ESCAPE, &act) && !lv.lyrics_open());
        nvBtn = lv.now_view_btn_rect();
        CHECK(lv.Click((nvBtn.left + nvBtn.right) / 2, (nvBtn.top + nvBtn.bottom) / 2, &act) && lv.now_view_open());
        Render(lv, folder + L"\\lyrics_from_nv_pre.png");
        lyrBtn = lv.lyrics_btn_rect();
        CHECK(lv.Click((lyrBtn.left + lyrBtn.right) / 2, (lyrBtn.top + lyrBtn.bottom) / 2, &act));
        CHECK(lv.lyrics_open());
        Render(lv, folder + L"\\lyrics_reopened.png");
        CHECK(IsRectEmpty(&lv.now_view_rect()));
        {
            RECT lcls = lv.lyrics_close_rect();
            CHECK(!IsRectEmpty(&lcls));
            CHECK(lv.Click((lcls.left + lcls.right) / 2, (lcls.top + lcls.bottom) / 2, &act));
            CHECK(!lv.lyrics_open());
        }
        Render(lv, folder + L"\\lyrics_after_back.png");
        CHECK(lv.now_view_open() && !IsRectEmpty(&lv.now_view_rect()));
        // Reopen and close by clicking Lyrics button again
        CHECK(lv.Click((lyrBtn.left + lyrBtn.right) / 2, (lyrBtn.top + lyrBtn.bottom) / 2, &act) && lv.lyrics_open());
        Render(lv, folder + L"\\lyrics_reopened_2.png");
        CHECK(lv.Click((lyrBtn.left + lyrBtn.right) / 2, (lyrBtn.top + lyrBtn.bottom) / 2, &act) && !lv.lyrics_open());
        CHECK(lv.now_view_open());
        RenderPixels(lv);
        CHECK(lv.Click((lyrBtn.left + lyrBtn.right) / 2, (lyrBtn.top + lyrBtn.bottom) / 2, &act) && lv.lyrics_open());
        CHECK(lv.KeyDown(VK_ESCAPE, &act) && act.type == Action::ToggleLyrics);
        CHECK(!lv.lyrics_open() && lv.now_view_open() && lv.page() == View::Page::Home);

        // Synced lyrics: 25 realistic lines + wrapped long line + >8s instrumental gap, mid-song render to lyrics.png
        std::wstring syncedSong = lyrRoot + L"\\test_song.flac";
        std::string syncedLrc =
            "[ar:Test Artist]\n"
            "[ti:Test Song]\n"
            "[00:05.00]City lights blur through the passenger glass\n"
            "[00:09.50]Neon reflections fade as we pass\n"
            "[00:14.00]Radio humming an old coastal tune\n"
            "[00:18.50]Drifting away underneath a pale moon\n"
            "[00:23.00]Every highway sign starts to glow in the rain\n"
            "[00:28.00]Washing the static right out of my brain\n"
            "[00:33.00]\n"
            "[00:44.00]Hold onto the rhythm while the midnight road unfolds and stretches out ahead\n"
            "[00:50.00]Chasing the horizon where the ocean meets the red\n"
            "[00:55.50]No need to hurry when the night is ours alone\n"
            "[01:01.00]Quiet stereo singing in a warm familiar tone\n"
            "[01:06.50]Past the empty harbor and the silent streetlights row\n"
            "[01:12.00]Every mile brings us somewhere we already know\n"
            "[01:18.00]Turn the dial down low and let the bassline breathe\n"
            "[01:24.00]Nothing left behind us that we ever need to leave\n"
            "[01:30.00]Silver on the water as the clouds begin to clear\n"
            "[01:36.00]Still another chorus ringing gentle in the ear\n";
        writeUtf8(lyrRoot + L"\\test_song.lrc", syncedLrc);

        // Position at 51.0s -> line index 8 ("Chasing the horizon...") is active, past & upcoming visible, instrumental gap "â™ª" before line 7
        lv.MouseMove(-1, -1);
        lv.SetNowPlaying({syncedSong, L"Test Song", L"Test Artist", 51.0, 180.0, 2, 0.75f});
        CHECK(lv.Click((lyrBtn.left + lyrBtn.right) / 2, (lyrBtn.top + lyrBtn.bottom) / 2, &act));
        CHECK(lv.lyrics_open());
        Render(lv, folder + L"\\lyrics.png");
        CHECK(lv.has_lyrics() && !lv.lyrics().plain);
        int activeIdx = lv.active_lyric_line();
        CHECK(activeIdx == 8);
        CHECK(lv.lyrics_scroll() > 0);
        // Active line sits ~1/3 from top of lyrics area
        const auto& srects = lv.lyrics_line_rects();
        CHECK(srects.size() == lv.lyrics().lines.size());
        if (activeIdx >= 0 && activeIdx < (int)srects.size()) {
            RECT ar = lv.lyrics_area_rect();
            RECT lr = srects[activeIdx];
            CHECK(!IsRectEmpty(&lr));
            int vpH = ar.bottom - ar.top;
            int lineCenter = (lr.top + lr.bottom) / 2 - ar.top;
            CHECK(std::abs(lineCenter - vpH / 3) < 60);
        }
        // Culling: line 0 is scrolled off-screen and has an empty rect
        CHECK(IsRectEmpty(&srects[0]));

        // Mid-gap: the break between 33s and 44s is drawn as dots (look at lyrics_gap.png), then back to 51s
        {
            NowPlaying gap = lv.now_playing();
            for (double pos : {33.3, 36.0, 40.0, 43.9}) {   // start, a third, two thirds, just before the singer
                gap.position = pos;
                lv.SetNowPlaying(gap);
                Render(lv, folder + L"\\lyrics_gap_" + std::to_wstring((int)pos) + L".png");
            }
            gap.position = 38.5;
            lv.SetNowPlaying(gap);
            Render(lv, folder + L"\\lyrics_gap.png");
            int gi = lv.active_lyric_line();
            CHECK(gi >= 0 && gi < (int)lv.lyrics().lines.size() && lv.lyrics().lines[gi].text == kLyricsGap);
            gap.position = 51.0;
            lv.SetNowPlaying(gap);
            Render(lv, folder + L"\\lyrics.png");
            CHECK(lv.active_lyric_line() == 8);
        }

        // Sub-second SetNowPlaying across a line boundary triggers repaint even within the same integer second
        {
            NowPlaying sub = lv.now_playing();
            sub.position = 55.2;
            lv.SetNowPlaying(sub);
            sub.position = 55.6;  // crosses 55.50s within second 55
            CHECK(lv.SetNowPlaying(sub));
            CHECK(lv.active_lyric_line() == 9);
        }

        // Click-to-seek on a visible upcoming line (line 11 at 66.50s)
        Render(lv, folder + L"\\lyrics_before_seek.png");
        const auto& clickRects = lv.lyrics_line_rects();
        CHECK(clickRects.size() > 11 && !IsRectEmpty(&clickRects[11]));
        if (clickRects.size() > 11 && !IsRectEmpty(&clickRects[11])) {
            RECT tr = clickRects[11];
            Action seekAct;
            CHECK(lv.Click((tr.left + tr.right) / 2, (tr.top + tr.bottom) / 2, &seekAct));
            CHECK(seekAct.type == Action::Seek);
            CHECK(std::fabs(seekAct.position - 66.5) < 1e-4);
            CHECK(std::fabs(lv.now_playing().position - 66.5) < 1e-4);
            CHECK(lv.active_lyric_line() == 11);
        }

        // Animation & 4-second wheel override tests with fake clock
        {
            static ULONGLONG fakeLyrNow = 50000;
            View::clock = [] { return fakeLyrNow; };
            View::animations_enabled = true;

            View avLyr;
            avLyr.SetLyricsDir(lyrRoot);
            avLyr.SetNowPlaying({syncedSong, L"Test Song", L"Test Artist", 6.0, 180.0, 2, 0.7f});
            Render(avLyr, folder + L"\\lyrics_anim_bar.png");
            RECT lb = avLyr.lyrics_btn_rect();
            Action a;
            CHECK(avLyr.Click((lb.left + lb.right) / 2, (lb.top + lb.bottom) / 2, &a));
            Render(avLyr, folder + L"\\lyrics_anim_start.png");
            CHECK(avLyr.lyrics_open() && avLyr.Animating() && avLyr.active_lyric_line() == 0);  // fading in
            fakeLyrNow += kPageAnimMs / 2;
            Render(avLyr, folder + L"\\lyrics_open_half.png");
            fakeLyrNow += kPageAnimMs;
            CHECK(avLyr.Advance());
            CHECK(!avLyr.Animating());
            View::animations_enabled = false;  // with animations off it opens at once
            {
                View still;
                still.SetLyricsDir(lyrRoot);
                still.SetNowPlaying({syncedSong, L"Test Song", L"Test Artist", 6.0, 180.0, 2, 0.7f});
                Render(still, folder + L"\\lyrics_still_bar.png");
                RECT sb = still.lyrics_btn_rect();
                Action sa;
                CHECK(still.Click((sb.left + sb.right) / 2, (sb.top + sb.bottom) / 2, &sa) && still.lyrics_open() && !still.Animating());
            }
            View::animations_enabled = true;

            // Advancing to a later line triggers smooth scroll animation
            avLyr.SetNowPlaying({syncedSong, L"Test Song", L"Test Artist", 67.0, 180.0, 2, 0.7f});
            CHECK(avLyr.Advance() && avLyr.Animating());
            int scroll0 = avLyr.lyrics_scroll();
            fakeLyrNow += 120;
            avLyr.Advance();
            int scrollMid = avLyr.lyrics_scroll();
            fakeLyrNow += 300;
            CHECK(avLyr.Advance());
            CHECK(!avLyr.Animating());
            int scrollDone = avLyr.lyrics_scroll();
            CHECK(scrollDone > scrollMid && scrollMid > scroll0);

            // Wheel scroll stops auto-follow for 4 s, then resumes
            {
                RECT ar = avLyr.lyrics_area_rect();
                avLyr.MouseMove((ar.left + ar.right) / 2, (ar.top + ar.bottom) / 2);
            }
            CHECK(avLyr.Wheel(360));  // scroll up
            int manualScroll = avLyr.lyrics_scroll();
            CHECK(manualScroll < scrollDone);
            // Advance song line during 4s window: active line changes, scroll stays at manualScroll
            avLyr.SetNowPlaying({syncedSong, L"Test Song", L"Test Artist", 73.0, 180.0, 2, 0.7f});
            CHECK(avLyr.active_lyric_line() == 12);
            fakeLyrNow += 3500;
            avLyr.Advance();
            CHECK(avLyr.lyrics_scroll() == manualScroll);
            CHECK(!avLyr.Animating());
            // Past 4000 ms: auto-follow resumes and animates back to active line
            fakeLyrNow += 600;
            CHECK(avLyr.Advance() && avLyr.Animating());
            fakeLyrNow += 400;
            avLyr.Advance();
            CHECK(!avLyr.Animating() && avLyr.lyrics_scroll() > manualScroll);

            // With animations off, line changes jump directly without animating
            View::animations_enabled = false;
            avLyr.SetNowPlaying({syncedSong, L"Test Song", L"Test Artist", 10.0, 180.0, 2, 0.7f});
            CHECK(avLyr.Advance() && !avLyr.Animating());
            CHECK(!avLyr.Advance());
            CHECK(avLyr.lyrics_scroll() == 0);

            View::clock = [] { return GetTickCount64(); };
        }

        // A line taller than the viewport follows from its start and can be scrolled through to the next line.
        {
            std::wstring longSong = lyrRoot + L"\\wrapped.flac";
            std::string longLrc = "[00:01.00]" + std::string(160, 'w');
            for (int i = 0; i < 270; ++i)
                longLrc += " A long verse rolls into the next phrase";
            writeUtf8(lyrRoot + L"\\wrapped.lrc", longLrc + "\n[00:08.00]Next line\n");
            lv.SetNowPlaying({longSong, L"Long verse", L"Test Artist", 5.0, 180.0, 1, 0.7f});
            RenderPixels(lv, 900, 720);
            const RECT area = lv.lyrics_area_rect();
            CHECK(lv.lyrics_line_rects().size() == 2 && lv.active_lyric_line() == 0);
            if (lv.lyrics_line_rects().size() == 2) {
                const RECT first = lv.lyrics_line_rects()[0];
                CHECK(lv.lyrics_scroll() == 10 && first.top == area.top && first.bottom == area.bottom);
                CHECK(IsRectEmpty(&lv.lyrics_line_rects()[1]));
                lv.MouseMove(area.left + 24, area.top + 24);
                CHECK(lv.Wheel(-200000) && lv.lyrics_scroll() > 2000);
                RenderPixels(lv, 900, 720);
                CHECK(!IsRectEmpty(&lv.lyrics_line_rects()[1]));
            }
        }
    }

    // Discord status: what is sent for a song, a pause, the DJ and a seek
    {
        discord::Track t;
        t.path = L"C:\\Music\\Daft Punk - Digital Love.flac";
        t.title = L"Digital Love";
        t.artist = L"Daft Punk";
        t.album = L"Discovery";
        t.position = 30.0;
        t.duration = 301.0;
        t.playing = true;
        std::string json = discord::ActivityJson(t, 1000000.0, 42);
        CHECK(json.find("\"cmd\":\"SET_ACTIVITY\"") != std::string::npos);
        CHECK(json.find("\"pid\":42") != std::string::npos);
        CHECK(json.find("\"type\":2") != std::string::npos);  // Listening to
        CHECK(json.find("\"details\":\"Digital Love\"") != std::string::npos);
        CHECK(json.find("\"state\":\"by Daft Punk\"") != std::string::npos);
        CHECK(json.find("\"start\":999970000,\"end\":1000271000") != std::string::npos);
        CHECK(json.find(std::string("\"large_image\":\"") + discord::kIcon + "\"") != std::string::npos);  // no cover: the icon
        CHECK(json.find("small_image") == std::string::npos);
        t.coverUrl = "https://img/cover.jpg";
        t.dj = true;
        json = discord::ActivityJson(t, 1000000.0, 42);
        CHECK(json.find("\"large_image\":\"https://img/cover.jpg\"") != std::string::npos);
        CHECK(json.find("\"small_text\":\"Midnight DJ is hosting\"") != std::string::npos);
        t.playing = false;
        CHECK(discord::ActivityJson(t, 1000000.0, 42).find("\"activity\":null") != std::string::npos);
        CHECK(JsonString(L"Say \"hi\"\\") == "\"Say \\\"hi\\\"\\\\\"");
        discord::Track one;
        one.title = L"X";
        one.playing = true;
        CHECK(discord::ActivityJson(one, 0, 1).find("\"details\":\"X \"") != std::string::npos);  // two letters at least

        std::string frame = discord::Frame(1, "{}");
        CHECK(frame.size() == 10 && frame[0] == 1 && frame[4] == 2 && frame.substr(8) == "{}");

        discord::Track a = t, b = t;
        a.playing = b.playing = true;
        a.clock = 100.0;
        b.clock = 110.0;
        b.position = a.position + 10.0;  // just playing on
        CHECK(!discord::NeedsUpdate(a, b, true));
        CHECK(discord::NeedsUpdate(a, b, false));
        b.position = a.position + 60.0;  // a seek
        CHECK(discord::NeedsUpdate(a, b, true));
        b.position = a.position + 10.0;
        b.title = L"Something Else";
        CHECK(discord::NeedsUpdate(a, b, true));
    }

    // Audio output device picker ("Connect to a device"): friendly names, icon classification, popover, strip, outside click & Escape
    {
        CHECK(FriendlyOutputName(L"WASAPI: Speakers (Realtek(R) Audio)") == L"Speakers (Realtek(R) Audio)");
        CHECK(FriendlyOutputName(L"DirectSound: Primary Sound Driver") == L"Primary Sound Driver");
        CHECK(FriendlyOutputName(L"WASAPI Exclusive: Headphones (Sony: XM5)") == L"Headphones (Sony: XM5)");
        CHECK(FriendlyOutputName(L"Default") == L"Default");
        CHECK(FriendlyOutputName(L"") == L"");

        CHECK(IsHeadphonesOutput(L"WASAPI: Headphones (Sony)"));
        CHECK(IsHeadphonesOutput(L"DirectSound: Headset Earphone (Quest)"));
        CHECK(IsHeadphonesOutput(L"WASAPI: Earbuds (Pixel)"));
        CHECK(IsHeadphonesOutput(L"WASAPI: SteamVR Audio"));
        CHECK(IsHeadphonesOutput(L"WASAPI: VR Audio"));
        CHECK(IsHeadphonesOutput(L"WASAPI: Meta Quest 3"));
        CHECK(!IsHeadphonesOutput(L"WASAPI: Speakers (Realtek(R) Audio)"));
        CHECK(!IsHeadphonesOutput(L"DirectSound: Primary Sound Driver"));
        CHECK(!IsHeadphonesOutput(L"WASAPI: Digital Audio (S/PDIF)"));

        CHECK(IsDefaultSpeakersOutput(L""));
        CHECK(IsDefaultSpeakersOutput(L"WASAPI: Speakers (Realtek(R) Audio)"));
        CHECK(IsDefaultSpeakersOutput(L"DirectSound: Primary Sound Driver"));
        CHECK(IsDefaultSpeakersOutput(L"WASAPI: Default"));
        CHECK(!IsDefaultSpeakersOutput(L"WASAPI: Headphones (WH-1000XM5)"));
        CHECK(!IsDefaultSpeakersOutput(L"WASAPI: Meta Quest 3"));
        CHECK(!IsDefaultSpeakersOutput(L"WASAPI: LG ULTRAGEAR (NVIDIA HD Audio)"));

        View dv;
        CHECK(ParseHome(kHome, dv.library));
        dv.SetNowPlaying({L"C:\\Music\\a.flac", L"Sexy Eyes", L"Dr. Hook", 45.0, 180.0, 2, 0.75f});
        std::vector<std::wstring> devs = {
            L"WASAPI: Speakers (Realtek(R) Audio)",
            L"WASAPI: Headphones (WH-1000XM5)",
            L"WASAPI: Meta Quest 3",
            L"WASAPI: LG ULTRAGEAR (NVIDIA HD Audio)",
        };
        CHECK(dv.SetOutputs(devs[0], devs));
        CHECK(!dv.SetOutputs(devs[0], devs));
        RenderPixels(dv);

        RECT devBtn = dv.device_btn_rect();
        CHECK(!IsRectEmpty(&devBtn));
        CHECK(devBtn.left > dv.queue_btn_rect().right && devBtn.right < dv.now_view_btn_rect().left);
        CHECK(IsRectEmpty(&dv.output_strip_rect()));
        CHECK(dv.now_bar_rect().bottom - dv.now_bar_rect().top == 80);
        CHECK(!dv.device_popover_open());

        Action dAct;
        CHECK(dv.Click((devBtn.left + devBtn.right) / 2, (devBtn.top + devBtn.bottom) / 2, &dAct));
        CHECK(dAct.type == Action::None && dv.device_popover_open());
        RenderPixels(dv);

        RECT pop = dv.device_popover_rect();
        CHECK(!IsRectEmpty(&pop) && pop.top == dv.main_rect().top && pop.bottom <= dv.now_bar_rect().top);
        CHECK(pop.right == W - 8 && dv.main_rect().right == pop.left - 8);
        CHECK(dv.device_current_friendly() == L"Speakers (Realtek(R) Audio)");
        auto others = dv.device_other_friendly();
        CHECK(others.size() == 3);
        if (others.size() == 3) {
            CHECK(others[0] == L"Headphones (WH-1000XM5)");
            CHECK(others[1] == L"Meta Quest 3");
            CHECK(others[2] == L"LG ULTRAGEAR (NVIDIA HD Audio)");
        }
        const auto& itemRects = dv.device_item_rects();
        CHECK(itemRects.size() == 3 && !IsRectEmpty(&itemRects[0]));
        dv.MouseMove((itemRects[0].left + itemRects[0].right) / 2, (itemRects[0].top + itemRects[0].bottom) / 2);
        Render(dv, folder + L"\\device_picker.png");

        // Close X button closes Connect panel without activating underlying controls
        RECT clsBtn = dv.connect_close_rect();
        CHECK(!IsRectEmpty(&clsBtn));
        CHECK(dv.Click((clsBtn.left + clsBtn.right) / 2, (clsBtn.top + clsBtn.bottom) / 2, &dAct) &&
              !dv.device_popover_open() && dAct.type == Action::None);
        RenderPixels(dv);
        CHECK(IsRectEmpty(&dv.device_popover_rect()));

        // Escape closes Connect panel
        devBtn = dv.device_btn_rect();
        CHECK(dv.Click((devBtn.left + devBtn.right) / 2, (devBtn.top + devBtn.bottom) / 2, &dAct) && dv.device_popover_open());
        CHECK(dv.KeyDown(VK_ESCAPE, &dAct) && !dv.device_popover_open() && dAct.type == Action::None);

        // Selecting a device returns full string, updates active device card, and shows Ember strip
        CHECK(dv.Click((devBtn.left + devBtn.right) / 2, (devBtn.top + devBtn.bottom) / 2, &dAct) && dv.device_popover_open());
        RenderPixels(dv);
        RECT pick = dv.device_item_rects()[0];
        CHECK(dv.Click((pick.left + pick.right) / 2, (pick.top + pick.bottom) / 2, &dAct));
        CHECK(dv.device_popover_open());
        CHECK(dAct.type == Action::SelectOutput);
        CHECK(dAct.path == L"WASAPI: Headphones (WH-1000XM5)");
        CHECK(dv.current_output() == L"WASAPI: Headphones (WH-1000XM5)");
        CHECK(dv.device_current_friendly() == L"Headphones (WH-1000XM5)");
        CHECK(dv.ShowOutputStrip());
        CHECK(dv.output_strip_text() == L"Playing on Headphones (WH-1000XM5)");

        dv.MouseMove(-1, -1);
        Render(dv, folder + L"\\device_strip.png");
        auto stripPixels = RenderPixels(dv);
        RECT strip = dv.output_strip_rect();
        CHECK(!IsRectEmpty(&strip) && strip.bottom == dv.now_bar_rect().bottom && strip.bottom - strip.top == 22);
        CHECK(dv.now_bar_rect().bottom - dv.now_bar_rect().top == 102);

        bool sawEmber = false, sawSoot = false;
        for (int y = strip.top + 4; y < strip.bottom - 4; ++y) {
            for (int x = strip.left + 20; x < strip.right - 20; ++x) {
                uint32_t px = stripPixels[(size_t)y * (size_t)W + (size_t)x];
                int r = (px >> 16) & 0xff, g = (px >> 8) & 0xff, b = px & 0xff;
                if (r == 232 && g == 118 && b == 92)
                    sawEmber = true;
                if (r < 60 && g < 40 && b < 40)
                    sawSoot = true;
            }
        }
        CHECK(sawEmber && sawSoot);

        // Close via Connect X, re-open via clicking the bottom strip, switch back to Speakers, verify strip hides
        clsBtn = dv.connect_close_rect();
        CHECK(dv.Click((clsBtn.left + clsBtn.right) / 2, (clsBtn.top + clsBtn.bottom) / 2, &dAct) && !dv.device_popover_open());
        CHECK(dv.Click((strip.left + strip.right) / 2, (strip.top + strip.bottom) / 2, &dAct) && dv.device_popover_open());
        CHECK(dv.SetOutputs(L"WASAPI: Headphones (WH-1000XM5)",
                            {L"WASAPI: Speakers (Realtek(R) Audio)", L"WASAPI: Headphones (WH-1000XM5)"}));
        CHECK(dv.device_other_friendly().size() == 1 && dv.device_other_friendly()[0] == L"Speakers (Realtek(R) Audio)");
        RECT backPick = dv.device_item_rects()[0];
        CHECK(dv.Click((backPick.left + backPick.right) / 2, (backPick.top + backPick.bottom) / 2, &dAct));
        CHECK(dAct.type == Action::SelectOutput && dAct.path == L"WASAPI: Speakers (Realtek(R) Audio)");
        RenderPixels(dv);
        CHECK(IsRectEmpty(&dv.output_strip_rect()) && dv.now_bar_rect().bottom - dv.now_bar_rect().top == 80);
    }

    // Bottom player bar heart: hidden when stopped, unliked/liked rendering & hover, SetLikes/Liked-page sync, long-title ellipsis, pop animation
    {
        auto pxAt = [](const std::vector<uint32_t>& px, int x, int y) {
            return px[(size_t)y * (size_t)W + (size_t)x];
        };
        auto rgbEq = [](uint32_t px, int er, int eg, int eb) {
            int r = (px >> 16) & 0xff, g = (px >> 8) & 0xff, b = px & 0xff;
            return r == er && g == eg && b == eb;
        };

        View bv;
        CHECK(ParseHome(kHome, bv.library));
        bv.library.lists.push_back({L"Your songs", L"library", bv.library.lists[0].tracks});

        // Hidden when nothing is playing
        bv.SetNowPlaying(NowPlaying{});
        RenderPixels(bv);
        CHECK(IsRectEmpty(&bv.heart_btn_rect()));
        Action a;
        CHECK(!bv.Click(160, bv.now_bar_rect().top + 30, &a));
        CHECK(a.type == Action::None);

        // Playing unliked track: outline Mist heart on Ink window ground, vertically centered with controls, 32px hit target
        NowPlaying np{L"C:\\Music\\b.flac", L"Seven Goblins", L"Masayoshi Takanaka", 64.0, 192.0, 2, 0.72f};
        CHECK(bv.SetNowPlaying(np));
        Render(bv, folder + L"\\bar_heart_off.png");
        auto offPixels = RenderPixels(bv);
        RECT hr = bv.heart_btn_rect();
        CHECK(!IsRectEmpty(&hr));
        CHECK((hr.right - hr.left) == 32 && (hr.bottom - hr.top) == 32);
        CHECK(std::abs((hr.top + hr.bottom) / 2 - (bv.now_bar_rect().top + 40)) <= 2);
        CHECK(hr.left > bv.now_bar_rect().left + 8 + 56 + 12);
        CHECK(hr.right < bv.shuffle_rect().left && hr.right < bv.seek_rect().left);

        int hx = (hr.left + hr.right) / 2;
        int hy = (hr.top + hr.bottom) / 2;
        CHECK(rgbEq(pxAt(offPixels, hx, hy), 8, 13, 31));  // unliked outline sits directly on Ink window ground
        int mistOutlinePx = 0, bonePxOff = 0, emberPxOff = 0;
        for (int y = hr.top + 4; y < hr.bottom - 4; ++y) {
            for (int x = hr.left + 4; x < hr.right - 4; ++x) {
                uint32_t px = pxAt(offPixels, x, y);
                int r = (px >> 16) & 0xff, g = (px >> 8) & 0xff, b = px & 0xff;
                if (b > r + 15 && r > 120 && r < 180)
                    ++mistOutlinePx;
                if (r > 210 && g > 205 && b > 195)
                    ++bonePxOff;
                if (r > 200 && g < 140 && b < 110)
                    ++emberPxOff;
            }
        }
        CHECK(mistOutlinePx > 10 && bonePxOff == 0 && emberPxOff == 0);

        // Hover brightens unliked outline cleanly (no filled pill box)
        CHECK(bv.MouseMove(hx, hy));
        auto hoverPixels = RenderPixels(bv);
        int brightHoverPx = 0;
        for (int y = hr.top + 4; y < hr.bottom - 4; ++y) {
            for (int x = hr.left + 4; x < hr.right - 4; ++x) {
                uint32_t px = pxAt(hoverPixels, x, y);
                int r = (px >> 16) & 0xff, g = (px >> 8) & 0xff, b = px & 0xff;
                if (r > 205 && g > 200 && b > 190)
                    ++brightHoverPx;
            }
        }
        CHECK(brightHoverPx > 10);
        CHECK(bv.MouseMove(-1, -1));

        // Click emits LikeTrack for playing path, updates IsLiked, and SetLikes flips state & renders filled Ember heart
        CHECK(bv.Click(hx, hy, &a));
        CHECK(a.type == Action::LikeTrack && a.path == np.path && bv.IsLiked(np.path));
        bv.SetLikes({});
        CHECK(!bv.IsLiked(np.path));
        auto resetOffPx = RenderPixels(bv);
        CHECK(rgbEq(pxAt(resetOffPx, hx, hy), 8, 13, 31));

        bv.SetLikes({np.path});
        CHECK(bv.IsLiked(np.path));
        Render(bv, folder + L"\\bar_heart_on.png");
        auto onPixels = RenderPixels(bv);
        CHECK(rgbEq(pxAt(onPixels, hx, hy), 232, 118, 92));  // liked heart filled in Ember (#E8765C)

        // Sync with Liked Songs page and track-row hearts
        Action nav;
        {
            RECT lkRc = bv.library_liked_rect();
            CHECK(!IsRectEmpty(&lkRc));
            CHECK(bv.Click((lkRc.left + lkRc.right) / 2, (lkRc.top + lkRc.bottom) / 2, &nav) && bv.page() == View::Page::Liked);
        }
        RenderPixels(bv);
        int likedRows = 0;
        for (int y = 300; y < bv.now_bar_rect().top; y += 8) {
            View probe = bv;
            Action ra;
            if (probe.Click(400, y, &ra) && probe.selected_track() >= 0)
                likedRows = std::max(likedRows, probe.selected_track() + 1);
        }
        CHECK(likedRows == 1);

        // Open Your songs and verify track row 1 (b.flac) shows its Ember heart, then unlike from the bar
        {
            RECT ysRc = bv.library_songs_rect();
            CHECK(!IsRectEmpty(&ysRc));
            CHECK(bv.Click((ysRc.left + ysRc.right) / 2, (ysRc.top + ysRc.bottom) / 2, &nav) && bv.page() == View::Page::Playlist);
        }
        RenderPixels(bv);
        CHECK(bv.track_heart_rects().size() >= 2);
        if (bv.track_heart_rects().size() >= 2) {
            auto listPx = RenderPixels(bv);
            RECT rh1 = bv.track_heart_rects()[1];
            CHECK(rgbEq(pxAt(listPx, (rh1.left + rh1.right) / 2, (rh1.top + rh1.bottom) / 2), 232, 118, 92));
        }

        CHECK(bv.Click(hx, hy, &a));
        CHECK(a.type == Action::UnlikeTrack && a.path == np.path && !bv.IsLiked(np.path));
        CHECK(bv.DoubleClick(hx, hy, &a));
        CHECK(a.type == Action::LikeTrack && bv.IsLiked(np.path));
        CHECK(bv.DoubleClick(hx, hy, &a));
        CHECK(a.type == Action::UnlikeTrack && !bv.IsLiked(np.path));

        // Case-insensitive path match keeps likes in sync across Windows path casing
        bv.SetLikes({L"C:\\Music\\b.flac"});
        NowPlaying upperNp = np;
        upperNp.path = L"c:\\music\\B.FLAC";
        bv.SetNowPlaying(upperNp);
        CHECK(bv.IsLiked(upperNp.path));
        RenderPixels(bv);
        RECT uhr = bv.heart_btn_rect();
        CHECK(bv.Click((uhr.left + uhr.right) / 2, (uhr.top + uhr.bottom) / 2, &a));
        CHECK(a.type == Action::UnlikeTrack && !bv.IsLiked(L"C:\\Music\\b.flac"));

        // Long title & artist truncate cleanly with ellipsis before the heart without overlapping it
        bv.SetLikes({});
        NowPlaying longBar{
            L"C:\\Music\\a.flac",
            L"An Extraordinarily Long Track Title That Must Truncate With Ellipsis Before The Bar Heart",
            L"An Extraordinarily Long Collective Artist Name That Also Truncates Before The Heart",
            125.0,
            248.0,
            2,
            0.40f};
        CHECK(bv.SetNowPlaying(longBar));
        Render(bv, folder + L"\\bar_heart_long_title.png");
        auto longPixels = RenderPixels(bv);
        RECT lhr = bv.heart_btn_rect();
        CHECK(!IsRectEmpty(&lhr) && (lhr.right - lhr.left) == 32 && (lhr.bottom - lhr.top) == 32);
        CHECK(lhr.right < bv.shuffle_rect().left && lhr.right < bv.seek_rect().left);
        bool clearGapBeforeHeart = true;
        for (int y = bv.now_bar_rect().top + 14; y <= bv.now_bar_rect().top + 60; ++y) {
            for (int x = lhr.left - 4; x < lhr.left; ++x) {
                if (!rgbEq(pxAt(longPixels, x, y), 8, 13, 31))
                    clearGapBeforeHeart = false;
            }
        }
        CHECK(clearGapBeforeHeart);
        int textLeftOfGap = 0;
        for (int y = bv.now_bar_rect().top + 22; y <= bv.now_bar_rect().top + 38; ++y) {
            for (int x = lhr.left - 24; x < lhr.left - 5; ++x) {
                uint32_t px = pxAt(longPixels, x, y);
                int r = (px >> 16) & 0xff;
                if (r > 120)
                    ++textLeftOfGap;
            }
        }
        CHECK(textLeftOfGap > 0);

        // Track without artist centers heart vertically with the centered single-line title
        NowPlaying noArtist{L"C:\\Music\\b.flac", L"Seven Goblins", L"", 10.0, 192.0, 2, 0.7f};
        bv.SetNowPlaying(noArtist);
        RenderPixels(bv);
        RECT nahr = bv.heart_btn_rect();
        CHECK(!IsRectEmpty(&nahr) && std::abs((nahr.top + nahr.bottom) / 2 - (bv.now_bar_rect().top + 40)) <= 2);

        // No bouncy pop animation on heart toggle (clean state change only)
        {
            View::animations_enabled = true;
            View av;
            CHECK(ParseHome(kHome, av.library));
            av.SetNowPlaying(np);
            RenderPixels(av);
            RECT ahr = av.heart_btn_rect();
            int ahx = (ahr.left + ahr.right) / 2, ahy = (ahr.top + ahr.bottom) / 2;
            CHECK(av.Click(ahx, ahy, &a) && a.type == Action::LikeTrack);
            CHECK(!av.Animating() && !av.Advance());
            CHECK(av.Click(ahx, ahy, &a) && a.type == Action::UnlikeTrack);
            CHECK(!av.Animating() && !av.Advance());
            View::animations_enabled = false;
        }
    }

    // New Midnight features: Spotify lyrics fade, Sleep timer, Smart Shuffle, Queue panel, Playlist editing
    {
        wchar_t tmpRoot[MAX_PATH]{};
        GetTempPathW(MAX_PATH, tmpRoot);
        std::wstring featDir = std::wstring(tmpRoot) + L"midnight_feat_" + std::to_wstring(GetCurrentProcessId());
        CreateDirectoryW(featDir.c_str(), nullptr);

        // Create two tiny solid BMP/PNG cover images on disk
        auto writeTestPng = [&](const std::wstring& path, BYTE r, BYTE g, BYTE b) {
            Gdiplus::Bitmap bmp(64, 64, PixelFormat32bppPARGB);
            Gdiplus::Graphics gg(&bmp);
            gg.Clear(Gdiplus::Color(255, r, g, b));
            CLSID pngClsid{};
            UINT count = 0, sz = 0;
            Gdiplus::GetImageEncodersSize(&count, &sz);
            std::string buf(sz, '\0');
            auto* enc = reinterpret_cast<Gdiplus::ImageCodecInfo*>(&buf[0]);
            Gdiplus::GetImageEncoders(count, sz, enc);
            for (UINT i = 0; i < count; ++i) {
                if (wcscmp(enc[i].MimeType, L"image/png") == 0) {
                    pngClsid = enc[i].Clsid;
                    break;
                }
            }
            bmp.Save(path.c_str(), &pngClsid, nullptr);
        };

        std::wstring artA = featDir + L"\\art_a.png";
        std::wstring artB = featDir + L"\\art_b.png";
        std::wstring artC = featDir + L"\\art_c.png";
        std::wstring customCover = featDir + L"\\custom_cover.png";
        writeTestPng(artA, 48, 92, 120);
        writeTestPng(artB, 140, 82, 66);
        writeTestPng(artC, 66, 128, 108);
        writeTestPng(customCover, 86, 160, 171);

        // 1. Spotify-style Lyrics animation (200ms fade: 255 bright Bone active, 178 half-lit past, 97 dim upcoming, plain static)
        {
            static ULONGLONG fakeNow = 100000;
            View::clock = [] { return fakeNow; };
            View::animations_enabled = true;

            std::wstring syncedTrack = featDir + L"\\synced_fade.flac";
            std::wstring lrcPath = featDir + L"\\synced_fade.lrc";
            {
                std::ofstream f(lrcPath, std::ios::binary | std::ios::trunc);
                f << "[00:05.00] Line zero far above\n"
                     "[00:10.00] Line one above\n"
                     "[00:15.00] Line two half lit past\n"
                     "[00:20.00] Line three already sung\n"
                     "[00:25.00] Line four glowing Bone now\n"
                     "[00:30.00] Line five upcoming dim\n"
                     "[00:35.00] Line six waiting next\n"
                     "[00:40.00] Line seven further down\n";
            }
            std::wstring plainTrack = featDir + L"\\plain_fade.flac";
            std::wstring txtPath = featDir + L"\\plain_fade.txt";
            {
                std::ofstream f(txtPath, std::ios::binary | std::ios::trunc);
                f << "Plain line one\nPlain line two\nPlain line three\n";
            }

            View lyrView;
            CHECK(ParseHome(kHome, lyrView.library));
            lyrView.SetLyricsDir(featDir);
            lyrView.SetNowPlaying({syncedTrack, L"Night Drive", L"Mira Vale", 26.0, 200.0, 2, 0.7f});
            RenderPixels(lyrView);
            Action a;
            RECT lb = lyrView.lyrics_btn_rect();
            CHECK(lyrView.Click((lb.left + lb.right) / 2, (lb.top + lb.bottom) / 2, &a));
            lyrView.Advance();
            fakeNow += kPageAnimMs + 40;
            lyrView.Advance();
            Render(lyrView, folder + L"\\lyrics_spotify.png");

            CHECK(lyrView.active_lyric_line() == 4);
            CHECK(lyrView.lyric_line_alpha(3) == 178);
            CHECK(lyrView.lyric_line_alpha(4) == 255);
            CHECK(lyrView.lyric_line_alpha(5) == 97);

            // Advance to line 5 -> fades over 200ms
            lyrView.SetNowPlaying({syncedTrack, L"Night Drive", L"Mira Vale", 30.5, 200.0, 2, 0.7f});
            CHECK(lyrView.lyrics_fade_animating());
            fakeNow += kLyricsFadeAnimMs / 2;
            lyrView.Advance();
            int midPrev = lyrView.lyric_line_alpha(4);
            int midNext = lyrView.lyric_line_alpha(5);
            CHECK(midPrev < 255 && midPrev > 178);
            CHECK(midNext > 97 && midNext < 255);
            fakeNow += kLyricsFadeAnimMs / 2 + 20;
            lyrView.Advance();
            CHECK(!lyrView.lyrics_fade_animating());
            CHECK(lyrView.lyric_line_alpha(4) == 178);
            CHECK(lyrView.lyric_line_alpha(5) == 255);

            // Click line 6 -> Action::Seek to 35.0s
            const auto& lrects = lyrView.lyrics_line_rects();
            CHECK(lrects.size() > 6 && !IsRectEmpty(&lrects[6]));
            if (lrects.size() > 6 && !IsRectEmpty(&lrects[6])) {
                CHECK(lyrView.Click((lrects[6].left + lrects[6].right) / 2, (lrects[6].top + lrects[6].bottom) / 2, &a));
                CHECK(a.type == Action::Seek && std::fabs(a.position - 35.0) < 1e-4);
            }

            // Animations off snaps immediately
            View::animations_enabled = false;
            lyrView.SetNowPlaying({syncedTrack, L"Night Drive", L"Mira Vale", 41.0, 200.0, 2, 0.7f});
            CHECK(!lyrView.lyrics_fade_animating());
            CHECK(lyrView.lyric_line_alpha(7) == 255);
            CHECK(lyrView.lyric_line_alpha(6) == 178);

            // Plain lyrics stay static, no animation, no seek on click
            View::animations_enabled = true;
            lyrView.SetNowPlaying({plainTrack, L"Plain Poem", L"Reader", 5.0, 120.0, 2, 0.7f});
            RenderPixels(lyrView);
            CHECK(lyrView.lyrics().plain);
            CHECK(!lyrView.lyrics_fade_animating());
            CHECK(lyrView.lyric_line_alpha(0) == 235 && lyrView.lyric_line_alpha(2) == 235);
            const auto& plainRects = lyrView.lyrics_line_rects();
            CHECK(!plainRects.empty() && !IsRectEmpty(&plainRects[0]));
            if (!plainRects.empty()) {
                Action noSeek;
                CHECK(!lyrView.Click((plainRects[0].left + plainRects[0].right) / 2,
                                     (plainRects[0].top + plainRects[0].bottom) / 2, &noSeek));
                CHECK(noSeek.type == Action::None);
            }
            View::animations_enabled = false;
            View::clock = [] { return GetTickCount64(); };
        }

        // 1b. Synced lyrics timing (0.2s lead, poll interpolation) and per-song offset (buttons, label reset, seek, TSV persistence, plain hidden)
        {
            static ULONGLONG fakeTimingNow = 300000;
            View::clock = [] { return fakeTimingNow; };
            View::animations_enabled = false;
            std::wstring syncedTrack = featDir + L"\\synced_fade.flac";
            std::wstring plainTrack = featDir + L"\\plain_fade.flac";

            // 0.2 s lead and interpolation between polls
            View tv;
            CHECK(ParseHome(kHome, tv.library));
            tv.SetLyricsDir(featDir);
            tv.SetNowPlaying({syncedTrack, L"Night Drive", L"Mira Vale", 4.79, 200.0, 1, 0.7f});
            RenderPixels(tv);
            Action a;
            RECT lb = tv.lyrics_btn_rect();
            CHECK(tv.Click((lb.left + lb.right) / 2, (lb.top + lb.bottom) / 2, &a));
            RenderPixels(tv);
            CHECK(tv.active_lyric_line() == -1);
            tv.SetNowPlaying({syncedTrack, L"Night Drive", L"Mira Vale", 4.80, 200.0, 1, 0.7f});
            CHECK(tv.active_lyric_line() == 0);
            tv.SetNowPlaying({syncedTrack, L"Night Drive", L"Mira Vale", 9.79, 200.0, 1, 0.7f});
            CHECK(tv.active_lyric_line() == 0);
            tv.SetNowPlaying({syncedTrack, L"Night Drive", L"Mira Vale", 9.80, 200.0, 1, 0.7f});
            CHECK(tv.active_lyric_line() == 1);

            // Paused playback does not interpolate when clock advances
            tv.SetNowPlaying({syncedTrack, L"Night Drive", L"Mira Vale", 9.60, 200.0, 1, 0.7f});
            CHECK(tv.active_lyric_line() == 0);
            CHECK(!tv.NeedsLyricsLiveTimer());
            tv.Advance();
            fakeTimingNow += 500;
            CHECK(!tv.Advance());
            CHECK(tv.active_lyric_line() == 0);

            // Playing interpolates continuously between polls (9.60 + 0.21 + 0.20 lead = 10.01 >= 10.00)
            tv.SetNowPlaying({syncedTrack, L"Night Drive", L"Mira Vale", 9.60, 200.0, 2, 0.7f});
            CHECK(tv.NeedsLyricsLiveTimer());
            CHECK(tv.active_lyric_line() == 0);
            tv.Advance();
            fakeTimingNow += 150;
            CHECK(!tv.Advance());
            CHECK(tv.active_lyric_line() == 0);
            fakeTimingNow += 60;
            CHECK(tv.Advance());
            CHECK(tv.active_lyric_line() == 1);
            CHECK(std::fabs(tv.live_lyric_position() - 9.81) < 1e-4);

            // Playing with animations enabled starts fade/scroll on interpolated boundary and re-anchors on next poll
            View::animations_enabled = true;
            tv.SetNowPlaying({syncedTrack, L"Night Drive", L"Mira Vale", 14.60, 200.0, 2, 0.7f});
            CHECK(tv.active_lyric_line() == 1);
            tv.Advance();
            fakeTimingNow += 220;
            CHECK(tv.Advance() && tv.Animating() && tv.lyrics_fade_animating());
            CHECK(tv.active_lyric_line() == 2);
            tv.SetNowPlaying({syncedTrack, L"Night Drive", L"Mira Vale", 14.85, 200.0, 2, 0.7f});
            CHECK(std::fabs(tv.live_lyric_position() - 14.85) < 1e-4);
            CHECK(tv.active_lyric_line() == 2);

            // Offset buttons, label reset, click-to-seek with offset, TSV save/load, and hidden for plain lyrics
            View::animations_enabled = false;
            View ov;
            CHECK(ParseHome(kHome, ov.library));
            ov.SetLyricsDir(featDir);
            ov.SetNowPlaying({syncedTrack, L"Night Drive", L"Mira Vale", 14.35, 200.0, 1, 0.7f});
            RenderPixels(ov);
            lb = ov.lyrics_btn_rect();
            CHECK(ov.Click((lb.left + lb.right) / 2, (lb.top + lb.bottom) / 2, &a));
            RenderPixels(ov);
            CHECK(ov.active_lyric_line() == 1);

            RECT earlierRc = ov.lyrics_earlier_rect();
            RECT laterRc = ov.lyrics_later_rect();
            CHECK(!IsRectEmpty(&earlierRc) && !IsRectEmpty(&laterRc));
            CHECK(earlierRc.right < laterRc.left && laterRc.right <= ov.lyrics_panel_rect().right);
            CHECK(IsRectEmpty(&ov.lyrics_offset_rect()));
            CHECK(ov.lyric_offset_label().empty());

            // Click Earlier -> +0.5 s: active line shifts from 1 (10s) to 2 (15s) at pos 14.35
            CHECK(ov.Click((earlierRc.left + earlierRc.right) / 2, (earlierRc.top + earlierRc.bottom) / 2, &a));
            CHECK(a.type == Action::SetLyricsOffset && std::fabs(a.position - 0.5) < 1e-6);
            CHECK(std::fabs(ov.lyric_offset() - 0.5) < 1e-6);
            CHECK(ov.lyric_offset_label() == L"+0.5 s");
            CHECK(ov.active_lyric_line() == 2);
            Render(ov, folder + L"\\lyrics_offset.png");
            auto offPixels = RenderPixels(ov);
            RECT offsetRc = ov.lyrics_offset_rect();
            earlierRc = ov.lyrics_earlier_rect();
            laterRc = ov.lyrics_later_rect();
            CHECK(!IsRectEmpty(&offsetRc) && laterRc.right < offsetRc.left);
            for (const RECT& rc : {offsetRc, earlierRc, laterRc}) {
                for (int py = rc.top; py < rc.bottom; ++py) {
                    for (int px = rc.left; px < rc.right; ++px) {
                        uint32_t c = offPixels[(size_t)py * (size_t)W + (size_t)px];
                        int r = (c >> 16) & 0xff, g = (c >> 8) & 0xff, b = c & 0xff;
                        CHECK(!(r == 232 && g == 118 && b == 92));  // no Ember on offset controls
                    }
                }
            }

            // Click-to-seek applies +0.5 s offset (line 3 at 20.00s seeks to 19.50s)
            const auto& offLineRects = ov.lyrics_line_rects();
            CHECK(offLineRects.size() > 3 && !IsRectEmpty(&offLineRects[3]));
            if (offLineRects.size() > 3 && !IsRectEmpty(&offLineRects[3])) {
                Action seekAct;
                CHECK(ov.Click((offLineRects[3].left + offLineRects[3].right) / 2,
                               (offLineRects[3].top + offLineRects[3].bottom) / 2, &seekAct));
                CHECK(seekAct.type == Action::Seek && std::fabs(seekAct.position - 19.5) < 1e-4);
                CHECK(ov.active_lyric_line() == 3);
            }

            // Save offsets atomically to lyrics_offsets.tsv, inspect format, and reload into a fresh View
            std::wstring offsetsFile = featDir + L"\\lyrics_offsets.tsv";
            std::wstring cafeSong = L"C:\\Music\\Caf\u00e9\\song.flac";
            auto toSave = ov.lyrics_offsets();
            toSave.push_back({cafeSong, -1.5});
            toSave.push_back({L"C:\\Music\\zero.flac", 0.0});
            CHECK(SaveLyricsOffsetsFile(offsetsFile, toSave));
            CHECK(GetFileAttributesW((offsetsFile + L".tmp").c_str()) == INVALID_FILE_ATTRIBUTES);
            std::string rawOffsets = ReadFileBytes(offsetsFile);
            CHECK(rawOffsets.find("\t0.5\n") != std::string::npos);
            CHECK(rawOffsets.find("Caf\xC3\xA9\\song.flac\t-1.5\n") != std::string::npos);
            CHECK(rawOffsets.find("zero.flac") == std::string::npos);

            std::vector<std::pair<std::wstring, double>> bomParsed;
            CHECK(ParseLyricsOffsets("\xEF\xBB\xBF" "C:\\a.flac\t+1.0\r\nC:\\a.flac\t0\r\nbad\tline\r\nC:\\b.flac\tabc\r\nC:\\c.flac\t-2.5\r\n", bomParsed));
            CHECK(bomParsed.size() == 1 && bomParsed[0].first == L"C:\\c.flac" && std::fabs(bomParsed[0].second - (-2.5)) < 1e-6);

            std::vector<std::pair<std::wstring, double>> reloadedOffsets;
            CHECK(LoadLyricsOffsetsFile(offsetsFile, reloadedOffsets));
            CHECK(reloadedOffsets.size() == 2);

            View ov2;
            CHECK(ParseHome(kHome, ov2.library));
            ov2.SetLyricsDir(featDir);
            ov2.SetLyricsOffsets(reloadedOffsets);
            std::wstring upperSynced = syncedTrack;
            for (wchar_t& ch : upperSynced)
                ch = (wchar_t)towupper(ch);
            ov2.SetNowPlaying({upperSynced, L"Night Drive", L"Mira Vale", 14.35, 200.0, 1, 0.7f});
            RenderPixels(ov2);
            lb = ov2.lyrics_btn_rect();
            CHECK(ov2.Click((lb.left + lb.right) / 2, (lb.top + lb.bottom) / 2, &a));
            RenderPixels(ov2);
            CHECK(std::fabs(ov2.lyric_offset() - 0.5) < 1e-6);
            CHECK(ov2.lyric_offset_label() == L"+0.5 s");
            CHECK(ov2.active_lyric_line() == 2);
            CHECK(!IsRectEmpty(&ov2.lyrics_offset_rect()));

            // Click Later 3 times (+0.5 -> 0.0 -> -0.5 -> -1.0), including DoubleClick
            laterRc = ov2.lyrics_later_rect();
            int lx = (laterRc.left + laterRc.right) / 2, ly = (laterRc.top + laterRc.bottom) / 2;
            CHECK(ov2.Click(lx, ly, &a) && a.type == Action::SetLyricsOffset && std::fabs(ov2.lyric_offset()) < 1e-6);
            CHECK(ov2.Click(lx, ly, &a) && a.type == Action::SetLyricsOffset && std::fabs(ov2.lyric_offset() - (-0.5)) < 1e-6);
            CHECK(ov2.DoubleClick(lx, ly, &a) && a.type == Action::SetLyricsOffset && std::fabs(ov2.lyric_offset() - (-1.0)) < 1e-6);
            CHECK(ov2.lyric_offset_label() == L"-1.0 s");
            ov2.SetNowPlaying({upperSynced, L"Night Drive", L"Mira Vale", 15.35, 200.0, 1, 0.7f});
            CHECK(ov2.active_lyric_line() == 1);
            ov2.SetNowPlaying({upperSynced, L"Night Drive", L"Mira Vale", 15.85, 200.0, 1, 0.7f});
            CHECK(ov2.active_lyric_line() == 2);
            RenderPixels(ov2);
            const auto& negLineRects = ov2.lyrics_line_rects();
            CHECK(negLineRects.size() > 2 && !IsRectEmpty(&negLineRects[2]));
            if (negLineRects.size() > 2 && !IsRectEmpty(&negLineRects[2])) {
                Action seekAct;
                CHECK(ov2.Click((negLineRects[2].left + negLineRects[2].right) / 2,
                                (negLineRects[2].top + negLineRects[2].bottom) / 2, &seekAct));
                CHECK(seekAct.type == Action::Seek && std::fabs(seekAct.position - 16.0) < 1e-4);
            }

            // Clicking the offset label resets to 0 and hides the label
            RenderPixels(ov2);
            offsetRc = ov2.lyrics_offset_rect();
            CHECK(!IsRectEmpty(&offsetRc));
            CHECK(ov2.Click((offsetRc.left + offsetRc.right) / 2, (offsetRc.top + offsetRc.bottom) / 2, &a));
            CHECK(a.type == Action::SetLyricsOffset && std::fabs(a.position) < 1e-6);
            CHECK(std::fabs(ov2.lyric_offset()) < 1e-6);
            CHECK(ov2.lyric_offset_label().empty());
            CHECK(ov2.lyrics_offsets().size() == 1);
            RenderPixels(ov2);
            CHECK(IsRectEmpty(&ov2.lyrics_offset_rect()));
            ov2.SetNowPlaying({upperSynced, L"Night Drive", L"Mira Vale", 14.85, 200.0, 1, 0.7f});
            CHECK(ov2.active_lyric_line() == 2);

            // Hidden for plain lyrics and missing lyrics
            ov2.SetNowPlaying({plainTrack, L"Plain Poem", L"Reader", 5.0, 120.0, 2, 0.7f});
            RenderPixels(ov2);
            CHECK(ov2.lyrics().plain);
            CHECK(IsRectEmpty(&ov2.lyrics_earlier_rect()));
            CHECK(IsRectEmpty(&ov2.lyrics_later_rect()));
            CHECK(IsRectEmpty(&ov2.lyrics_offset_rect()));
            CHECK(!ov2.NeedsLyricsLiveTimer());

            ov2.SetNowPlaying({featDir + L"\\no_such_lyrics.flac", L"Missing", L"Artist", 5.0, 120.0, 2, 0.7f});
            RenderPixels(ov2);
            CHECK(!ov2.has_lyrics());
            CHECK(IsRectEmpty(&ov2.lyrics_earlier_rect()));
            CHECK(IsRectEmpty(&ov2.lyrics_later_rect()));
            CHECK(IsRectEmpty(&ov2.lyrics_offset_rect()));

            DeleteFileW(offsetsFile.c_str());
            View::clock = [] { return GetTickCount64(); };
        }

        // 2. Sleep timer: moon button, 8 presets (5..1h, End of track, Turn off), countdown, fires pause fade
        {
            static ULONGLONG fakeSleepNow = 200000;
            View::clock = [] { return fakeSleepNow; };

            View sv;
            CHECK(ParseHome(kHome, sv.library));
            sv.SetNowPlaying({L"C:\\Music\\b.flac", L"Seven Goblins", L"Masayoshi Takanaka", 45.0, 192.0, 2, 0.8f});
            RenderPixels(sv);
            RECT sbtn = sv.sleep_btn_rect();
            CHECK(!IsRectEmpty(&sbtn));
            CHECK(sbtn.left > sv.seek_rect().right && sbtn.right < sv.lyrics_btn_rect().left);

            Action a;
            CHECK(sv.Click((sbtn.left + sbtn.right) / 2, (sbtn.top + sbtn.bottom) / 2, &a));
            CHECK(sv.sleep_menu_open());
            RenderPixels(sv);
            CHECK(sv.sleep_item_rects().size() == 8);  // 5, 10, 15, 30, 45, 1h, End of track, Turn off

            // Select "15 min" (index 2)
            RECT min15 = sv.sleep_item_rects()[2];
            CHECK(sv.Click((min15.left + min15.right) / 2, (min15.top + min15.bottom) / 2, &a));
            CHECK(a.type == Action::SetSleepTimer && a.list == 15);
            CHECK(!sv.sleep_menu_open() && sv.sleep_active());
            CHECK(sv.sleep_remaining_text() == L"15:00");

            fakeSleepNow += 65000;  // 13:55 left
            CHECK(sv.sleep_remaining_text() == L"13:55");
            // Open menu while active so screenshot displays active countdown + active highlight
            sbtn = sv.sleep_btn_rect();
            CHECK(sv.Click((sbtn.left + sbtn.right) / 2, (sbtn.top + sbtn.bottom) / 2, &a));
            CHECK(sv.sleep_menu_open());
            Render(sv, folder + L"\\sleep_timer.png");

            // Close menu, test End of track and Turn off
            RECT eot = sv.sleep_item_rects()[6];
            CHECK(sv.Click((eot.left + eot.right) / 2, (eot.top + eot.bottom) / 2, &a));
            CHECK(a.type == Action::SetSleepEndOfTrack);
            CHECK(sv.sleep_timer().mode == SleepTimerState::Mode::EndOfTrack);
            CHECK(sv.sleep_remaining_text() == L"End of track");

            // Switch to 5 min and advance to expiry
            CHECK(sv.Click((sbtn.left + sbtn.right) / 2, (sbtn.top + sbtn.bottom) / 2, &a));
            RenderPixels(sv);
            RECT min5 = sv.sleep_item_rects()[0];
            CHECK(sv.Click((min5.left + min5.right) / 2, (min5.top + min5.bottom) / 2, &a));
            CHECK(a.type == Action::SetSleepTimer && a.list == 5);
            fakeSleepNow += 5ULL * 60000ULL + 10;
            CHECK(sv.Advance());
            CHECK(sv.ConsumeSleepFired());
            CHECK(!sv.sleep_active());

            // Check 3s EaseOutCubic volume fade curve used for sleep pause
            CHECK(std::fabs(FadeVolume(0.8f, 0.0f, 0.0, 3.0) - 0.8f) < 1e-4f);
            float midFade = FadeVolume(0.8f, 0.0f, 1.5, 3.0);
            CHECK(std::fabs(midFade - 0.1f) < 1e-4f);
            CHECK(std::fabs(FadeVolume(0.8f, 0.0f, 3.0, 3.0) - 0.0f) < 1e-4f);

            // Turn off
            CHECK(sv.Click((sbtn.left + sbtn.right) / 2, (sbtn.top + sbtn.bottom) / 2, &a));
            RenderPixels(sv);
            min5 = sv.sleep_item_rects()[0];
            sv.Click((min5.left + min5.right) / 2, (min5.top + min5.bottom) / 2, &a);
            CHECK(sv.sleep_active());
            sv.Click((sbtn.left + sbtn.right) / 2, (sbtn.top + sbtn.bottom) / 2, &a);
            RenderPixels(sv);
            RECT turnOff = sv.sleep_item_rects()[7];
            CHECK(sv.Click((turnOff.left + turnOff.right) / 2, (turnOff.top + turnOff.bottom) / 2, &a));
            CHECK(a.type == Action::CancelSleepTimer && !sv.sleep_active());

            View::clock = [] { return GetTickCount64(); };
        }

        // 3. Smart Shuffle: 3 states, fitting recommendations (liked/well-played first, no duplicates/game rips/stems)
        {
            View ssv;
            PlaylistItem userPl{L"Late Night Chill", L"user", {}, L"Calm"};
            userPl.tracks.push_back({L"C:\\Music\\base1.flac", L"Driftwood", L"Mira Vale", L"Ambient;Lo-Fi", artA, 78, 190});
            userPl.tracks.push_back({L"C:\\Music\\base2.flac", L"Harbor Mist", L"Kestrel", L"Jazz", artB, 88, 210});
            userPl.tracks.push_back({L"C:\\Music\\base3.flac", L"Night Bus", L"Sora", L"Lo-Fi", artC, 82, 185});

            PlaylistItem repeatPl{L"On Repeat", L"repeat", {
                {L"C:\\Music\\well_played_fit.flac", L"Rain Window", L"Aria", L"Ambient", artB, 72, 205},
            }};
            PlaylistItem libPl{L"Your songs", L"library", {
                userPl.tracks[0],
                userPl.tracks[1],
                userPl.tracks[2],
                {L"C:\\Music\\liked_fit.flac", L"Tidepool", L"Mira Vale", L"Ambient", artA, 76, 195},
                {L"C:\\Music\\well_played_fit.flac", L"Rain Window", L"Aria", L"Ambient", artB, 72, 205},
                {L"C:\\Music\\mood_fit.flac", L"Quiet Keys", L"Nori", L"Piano", artC, 70, 175},
                {L"C:\\Music\\no_match.flac", L"Arena Blaster", L"Iron Fist", L"Death Metal", artB, 175, 220},
                {L"C:\\Music\\game_genre.flac", L"Boss Theme", L"OST", L"Bosses", artA, 150, 140},
                {L"C:\\Music\\Ocarina of Time\\forest.flac", L"Lost Woods Rip", L"N64", L"Ambient", artC, 90, 130},
                {L"C:\\Music\\liked_vocals_(Vocals).flac", L"Tidepool Stem", L"Mira Vale", L"Ambient", artA, 76, 195},
                {L"C:\\Music\\htdemucs_model_base1.flac", L"Model Stem", L"Mira Vale", L"Ambient", artA, 78, 190},
            }, L"Library"};

            ssv.library.lists.push_back(userPl);
            ssv.library.lists.push_back(repeatPl);
            ssv.library.lists.push_back(libPl);
            ssv.SetLikes({L"C:\\Music\\liked_fit.flac"});
            ssv.OpenPlaylistPage(0);
            ssv.SetNowPlaying({userPl.tracks[0].path, userPl.tracks[0].title, userPl.tracks[0].artist, 12.0, 190.0, 2, 0.7f});
            RenderPixels(ssv);

            RECT sh = ssv.shuffle_rect();
            Action a;
            CHECK(ssv.shuffle_mode() == ShuffleMode::Off);
            CHECK(ssv.Click((sh.left + sh.right) / 2, (sh.top + sh.bottom) / 2, &a));
            CHECK(a.type == Action::ToggleShuffle && ssv.shuffle_mode() == ShuffleMode::On);
            CHECK(ssv.Click((sh.left + sh.right) / 2, (sh.top + sh.bottom) / 2, &a));
            CHECK(a.type == Action::ToggleShuffle && ssv.shuffle_mode() == ShuffleMode::Smart);

            const auto& picks = ssv.smart_picks();
            CHECK(picks.size() >= 3);
            if (picks.size() >= 3) {
                CHECK(picks[0].path == L"C:\\Music\\liked_fit.flac");
                CHECK(picks[1].path == L"C:\\Music\\well_played_fit.flac");
                CHECK(picks[2].path == L"C:\\Music\\mood_fit.flac");
            }
            for (const auto& pk : picks) {
                CHECK(pk.path != L"C:\\Music\\base1.flac" && pk.path != L"C:\\Music\\base2.flac" &&
                      pk.path != L"C:\\Music\\base3.flac");
                CHECK(pk.path != L"C:\\Music\\no_match.flac");
                CHECK(pk.path != L"C:\\Music\\game_genre.flac");
                CHECK(pk.path.find(L"Ocarina of Time") == std::wstring::npos);
                CHECK(pk.path.find(L"(Vocals)") == std::wstring::npos);
                CHECK(pk.path.find(L"_model_") == std::wstring::npos);
            }
            auto disp = ssv.PlaylistDisplayTracks(0);
            CHECK(disp.size() > 3 && !disp[0].recommended && disp[3].recommended);
            ssv.MouseMove(500, 400);
            ssv.Wheel(-180);
            Render(ssv, folder + L"\\smart_shuffle.png");

            CHECK(ssv.Click((sh.left + sh.right) / 2, (sh.top + sh.bottom) / 2, &a));
            CHECK(a.type == Action::ToggleShuffle && ssv.shuffle_mode() == ShuffleMode::Off);
        }

        // 4. Queue panel: Now playing, Next in queue, Next from <list>, drag reorder, x/right-click remove, Clear queue
        {
            View qv;
            CHECK(ParseHome(kHome, qv.library));
            qv.SetNowPlaying({L"C:\\Music\\a.flac", L"Sexy Eyes", L"Dr. Hook", 30.0, 180.0, 2, 0.7f});
            RenderPixels(qv);

            RECT qb = qv.queue_btn_rect();
            CHECK(!IsRectEmpty(&qb));
            Action a;
            CHECK(qv.Click((qb.left + qb.right) / 2, (qb.top + qb.bottom) / 2, &a));
            CHECK(a.type == Action::ToggleQueue && qv.queue_open());

            std::vector<QueueItem> nextInQ = {
                {{L"C:\\Music\\q1.flac", L"Queued Midnight", L"Mira Vale", L"Ambient", artA, 78, 190}, false},
                {{L"C:\\Music\\q2.flac", L"Queued Horizon", L"Sora", L"Jazz", artB, 92, 210}, false},
            };
            std::vector<QueueItem> nextFrom = {
                {{L"C:\\Music\\b.flac", L"Seven Goblins", L"Masayoshi Takanaka", L"Jazz", artC, 137, 192}, false},
                {{L"C:\\Music\\rec.flac", L"Rain Window", L"Aria", L"Ambient", artA, 72, 205}, true},
            };
            qv.SetQueue(L"On Repeat", nextInQ, nextFrom);
            Render(qv, folder + L"\\queue_panel.png");
            CHECK(!IsRectEmpty(&qv.queue_panel_rect()));
            CHECK(qv.queue_next_rects().size() == 2 && qv.queue_upcoming_rects().size() == 2);

            // Drag reorder queued item 0 -> 1
            RECT r0 = qv.queue_next_rects()[0];
            RECT r1 = qv.queue_next_rects()[1];
            int rx0 = (r0.left + r0.right) / 2 - 20;
            int ry0 = (r0.top + r0.bottom) / 2;
            int ry1 = (r1.top + r1.bottom) / 2;
            CHECK(qv.Click(rx0, ry0, &a));
            CHECK(qv.MouseMove(rx0, ry0 + 6, &a));
            CHECK(qv.dragging_queue_row());
            CHECK(qv.MouseMove(rx0, ry1, &a));
            CHECK(qv.MouseUp(rx0, ry1, &a));
            CHECK(a.type == Action::QueueReorder && a.list == 0 && a.track == 0 && a.sourceList == 1);
            CHECK(qv.queue_next()[0].track.path == L"C:\\Music\\q2.flac");
            CHECK(qv.queue_next()[1].track.path == L"C:\\Music\\q1.flac");

            // Click 'x' button to remove first item in Next in queue
            RenderPixels(qv);
            RECT x0 = qv.queue_next_remove_rects()[0];
            CHECK(qv.Click((x0.left + x0.right) / 2, (x0.top + x0.bottom) / 2, &a));
            CHECK(a.type == Action::QueueRemove && a.list == 0 && a.track == 0);
            CHECK(qv.queue_next().size() == 1);

            // Right-click Next from list item -> Remove from queue
            RenderPixels(qv);
            RECT u0 = qv.queue_upcoming_rects()[0];
            CHECK(qv.RightClick((u0.left + u0.right) / 2 - 20, (u0.top + u0.bottom) / 2));
            CHECK(qv.menu_open());
            RECT mrc = qv.menu_rect();
            // Item 1 in QueueRow menu is "Remove from queue"
            CHECK(qv.Click((mrc.left + mrc.right) / 2, mrc.bottom - 18, &a));
            CHECK(a.type == Action::QueueRemove && a.list == 1 && a.track == 0);
            CHECK(qv.queue_upcoming().size() == 1);

            // The song changes while a row's menu is open: the menu stays with its song, or closes if that song left the queue
            std::vector<QueueItem> four = {nextFrom[0], nextFrom[1], nextInQ[0], nextInQ[1]};
            qv.SetQueue(L"On Repeat", {}, four);
            RenderPixels(qv);
            RECT u1 = qv.queue_upcoming_rects()[1];
            CHECK(qv.RightClick((u1.left + u1.right) / 2 - 20, (u1.top + u1.bottom) / 2));
            qv.SetQueue(L"On Repeat", {}, {four[1], four[2], four[3]});
            CHECK(qv.menu_open());
            mrc = qv.menu_rect();
            CHECK(qv.Click((mrc.left + mrc.right) / 2, mrc.bottom - 18, &a));
            CHECK(a.type == Action::QueueRemove && a.list == 1 && a.track == 0 && a.path == four[1].track.path);

            qv.SetQueue(L"On Repeat", {}, four);
            RenderPixels(qv);
            u1 = qv.queue_upcoming_rects()[1];
            CHECK(qv.RightClick((u1.left + u1.right) / 2 - 20, (u1.top + u1.bottom) / 2));
            qv.SetQueue(L"On Repeat", {}, {four[2], four[3]});
            CHECK(!qv.menu_open());
            qv.SetQueue(L"On Repeat", nextInQ, nextFrom);

            // Clear queue button
            RenderPixels(qv);
            RECT clr = qv.queue_clear_rect();
            CHECK(!IsRectEmpty(&clr));
            CHECK(qv.Click((clr.left + clr.right) / 2, (clr.top + clr.bottom) / 2, &a));
            CHECK(a.type == Action::QueueClear && qv.queue_next().empty());
        }

        // 5. Playlist editing: inline/menu rename, custom cover + 2x2 mosaic fallback, drag reorder, TSV save/load
        {
            View pv;
            PlaylistItem userPl{L"My Playlist 1", L"user", {
                {L"C:\\Music\\t1.flac", L"Track One", L"Artist A", L"Jazz", artA, 90, 180},
                {L"C:\\Music\\t2.flac", L"Track Two", L"Artist B", L"Ambient", artB, 78, 200},
                {L"C:\\Music\\t3.flac", L"Track Three", L"Artist C", L"Soul", artC, 96, 190},
            }};
            pv.library.lists.push_back(userPl);
            pv.OpenPlaylistPage(0);
            RenderPixels(pv);

            // Inline rename via title click
            RECT trc = pv.playlist_title_rect();
            CHECK(!IsRectEmpty(&trc));
            Action a;
            CHECK(pv.Click((trc.left + trc.right) / 2, (trc.top + trc.bottom) / 2, &a));
            CHECK(pv.renaming() && pv.renaming_list() == 0);
            pv.RenameClear(&a);
            for (wchar_t ch : std::wstring(L"After Hours"))
                CHECK(pv.TypeRenameChar(ch, &a));
            CHECK(pv.TypeRenameChar(L'\r', &a));
            CHECK(!pv.renaming() && a.type == Action::RenamePlaylist && pv.library.lists[0].name == L"After Hours");

            // A name another list already has is not taken over
            pv.library.lists.push_back({L"Gym", L"user", {}});
            CHECK(pv.Click((trc.left + trc.right) / 2, (trc.top + trc.bottom) / 2, &a) && pv.renaming());
            pv.RenameClear(&a);
            pv.RenamePaste(L"gym");
            pv.TypeRenameChar(L'\r', &a);
            CHECK(a.type == Action::None && pv.library.lists[0].name == L"After Hours");
            pv.library.lists.pop_back();

            // The caret follows the text: a trailing space moves it right, Backspace moves it back
            {
                RenderPixels(pv);
                RECT tr2 = pv.playlist_title_rect();
                CHECK(pv.Click((tr2.left + tr2.right) / 2, (tr2.top + tr2.bottom) / 2, &a) && pv.renaming());
                pv.RenameClear(&a);
                for (wchar_t ch : std::wstring(L"Citypop"))
                    pv.TypeRenameChar(ch, &a);
                RenderPixels(pv);
                float word = pv.rename_caret_x();
                pv.TypeRenameChar(L' ', &a);
                RenderPixels(pv);
                float spaced = pv.rename_caret_x();
                CHECK(spaced > word + 4.0f);
                pv.TypeRenameChar(L'', &a);
                RenderPixels(pv);
                CHECK(std::fabs(pv.rename_caret_x() - word) < 0.5f);
                // right after the word, not a gap ahead of it: "Citypop" at 30 px bold is well under 140 px wide
                CHECK(word - (float)tr2.left < 200.0f);
                pv.TypeRenameChar(27, &a);
            }

            // Right-click menu Rename
            RenderPixels(pv);
            trc = pv.playlist_title_rect();
            CHECK(pv.RightClick((trc.left + trc.right) / 2, (trc.top + trc.bottom) / 2));
            CHECK(pv.menu_open());
            RECT mrc = pv.menu_rect();
            CHECK(pv.Click((mrc.left + mrc.right) / 2, mrc.top + 16, &a));
            CHECK(pv.renaming());
            pv.RenameClear(&a);
            pv.RenamePaste(L"Midnight Tape");
            CHECK(pv.TypeRenameChar(L'\r', &a));
            CHECK(a.type == Action::RenamePlaylist && pv.library.lists[0].name == L"Midnight Tape");

            // Click cover emits ChoosePlaylistCover; SetPlaylistCover sets cover; missing cover falls back cleanly
            RenderPixels(pv);
            RECT crc = pv.playlist_cover_rect();
            CHECK(!IsRectEmpty(&crc));
            CHECK(pv.Click((crc.left + crc.right) / 2, (crc.top + crc.bottom) / 2, &a));
            CHECK(a.type == Action::ChoosePlaylistCover && a.list == 0);
            pv.SetPlaylistCover(0, customCover);
            CHECK(pv.library.lists[0].cover == customCover);

            // Drag track 0 -> 2
            RenderPixels(pv);
            CHECK(pv.track_row_rects().size() == 3);
            RECT r0 = pv.track_row_rects()[0];
            RECT r2 = pv.track_row_rects()[2];
            int px0 = (r0.left + r0.right) / 2;
            int py0 = (r0.top + r0.bottom) / 2;
            int py2 = (r2.top + r2.bottom) / 2;
            CHECK(pv.Click(px0, py0, &a));
            CHECK(pv.MouseMove(px0, py0 + 6, &a));
            CHECK(pv.dragging_playlist_row());
            CHECK(pv.MouseMove(px0, py2, &a));
            CHECK(pv.MouseUp(px0, py2, &a));
            CHECK(a.type == Action::ReorderTrack && a.list == 0 && a.track == 0 && a.sourceList == 2);
            CHECK(pv.library.lists[0].tracks[0].path == L"C:\\Music\\t2.flac");
            CHECK(pv.library.lists[0].tracks[2].path == L"C:\\Music\\t1.flac");
            Render(pv, folder + L"\\playlist_edit.png");

            // Persistence round-trip through user_playlists.tsv
            std::wstring plFile = featDir + L"\\user_playlists.tsv";
            CHECK(SaveUserPlaylistsFile(plFile, pv.library));
            Library reloaded;
            CHECK(LoadHomeFile(plFile, reloaded));
            CHECK(reloaded.lists.size() == 1);
            CHECK(reloaded.lists[0].name == L"Midnight Tape");
            CHECK(reloaded.lists[0].cover == customCover);
            CHECK(reloaded.lists[0].tracks.size() == 3);
            CHECK(reloaded.lists[0].tracks[0].path == L"C:\\Music\\t2.flac");
            CHECK(reloaded.lists[0].tracks[2].path == L"C:\\Music\\t1.flac");

            // Deleting/removing cover falls back cleanly to 2x2 collage render without crash, and "â‹¯" -> Remove cover works
            DeleteFileW(customCover.c_str());
            pv.InvalidateArt(customCover);
            RenderPixels(pv);
            RenderPixels(pv);
            RECT moreRc = pv.playlist_more_rect();
            CHECK(!IsRectEmpty(&moreRc));
            CHECK(pv.Click((moreRc.left + moreRc.right) / 2, (moreRc.top + moreRc.bottom) / 2, &a) && pv.menu_open());
            RECT mmr = pv.menu_rect();
            CHECK(pv.Click((mmr.left + mmr.right) / 2, mmr.bottom - 6 - 34 - 9 - 17, &a));
            CHECK(a.type == Action::RemovePlaylistCover && pv.library.lists[0].cover.empty());

            // "..." -> Delete asks the host (it confirms); the view only removes the list when told to
            RenderPixels(pv);
            moreRc = pv.playlist_more_rect();
            CHECK(pv.Click((moreRc.left + moreRc.right) / 2, (moreRc.top + moreRc.bottom) / 2, &a) && pv.menu_open());
            mmr = pv.menu_rect();
            CHECK(pv.Click((mmr.left + mmr.right) / 2, mmr.bottom - 6 - 17, &a));
            CHECK(a.type == Action::DeletePlaylist && a.list == 0 && pv.library.lists.size() == 1);
            pv.DeletePlaylist(0);
            CHECK(pv.library.lists.empty() && pv.page() == View::Page::Home);
            RenderPixels(pv);
        }

        // 6. Deleting a playlist shifts later list indexes; Recommended songs under a user playlist
        {
            View dv;
            PlaylistItem lib{L"Your songs", L"library", {}};
            for (int i = 0; i < 30; ++i)
                lib.tracks.push_back({L"C:\\Music\\s" + std::to_wstring(i) + L".flac", L"Song " + std::to_wstring(i),
                                      i % 3 == 0 ? L"Artist A" : L"Artist " + std::to_wstring(i), i % 2 ? L"Jazz" : L"Rock",
                                      L"", 100, 200});
            dv.library.lists.push_back(lib);
            dv.library.lists.push_back({L"First", L"user", {lib.tracks[0], lib.tracks[3]}});
            dv.library.lists.push_back({L"Second", L"user", {lib.tracks[1]}});
            dv.library.lists.push_back({L"Empty", L"user", {}});

            const std::vector<TrackItem>& recs = dv.PlaylistSuggestions(1);
            CHECK(recs.size() == 10);
            std::set<std::wstring> seen;
            for (const TrackItem& tr : recs) {
                CHECK(tr.path != lib.tracks[0].path && tr.path != lib.tracks[3].path);
                CHECK(seen.insert(tr.path).second);
            }
            CHECK(recs[0].artist == L"Artist A");   // same artist as the list ranks first
            CHECK(dv.PlaylistSuggestions(3).size() == 10);   // an empty list is filled from the whole library

            dv.OpenPlaylistPage(2);
            RenderPixels(dv);
            Render(dv, folder + L"\\playlist_recommended.png");
            CHECK(dv.content_height() > 10 * 56);
            dv.DeletePlaylist(1);
            CHECK(dv.library.lists.size() == 3 && dv.library.lists[1].name == L"Second");
            CHECK(dv.page() == View::Page::Playlist && dv.current_list() == 1);
            dv.DeletePlaylist(0);   // the library list is not a user playlist: left alone
            CHECK(dv.library.lists.size() == 3);

            // A refresh with one more mix in front keeps the same playlist open; one without it goes Home
            Library next = dv.library;
            next.lists.insert(next.lists.begin(), {L"New mix", L"daily", {}});
            dv.SetPlayingListIndex(2);
            dv.SetLibrary(next);
            CHECK(dv.page() == View::Page::Playlist && dv.current_list() == 2 && dv.playing_list_index() == 3);
            next.lists.erase(next.lists.begin() + 2);
            dv.SetLibrary(next);
            CHECK(dv.page() == View::Page::Home && dv.playing_list_index() == 2);
        }

        DeleteFileW(artA.c_str());
        DeleteFileW(artB.c_str());
        DeleteFileW(artC.c_str());
        DeleteFileW(customCover.c_str());
        DeleteFileW((featDir + L"\\synced_fade.lrc").c_str());
        DeleteFileW((featDir + L"\\plain_fade.txt").c_str());
        DeleteFileW((featDir + L"\\user_playlists.tsv").c_str());
        RemoveDirectoryW(featDir.c_str());
    }

    // Part A & B acceptance suite: 1280x800 & 900x720 layouts, Top Bar, Your Library chips/search/sort/collapse,
    // Connect panel, Right Panel views, Ember-role pixel audit, and the 6 required showcase PNGs.
    {
        std::wstring suitDir = folder + L"\\_suite_assets";
        CreateDirectoryW(suitDir.c_str(), nullptr);
        auto makeTileArt = [&](const std::wstring& path, BYTE r, BYTE g, BYTE b) {
            Gdiplus::Bitmap bmp(96, 96, PixelFormat32bppPARGB);
            Gdiplus::Graphics gg(&bmp);
            Gdiplus::LinearGradientBrush grad(Gdiplus::Point(0, 0), Gdiplus::Point(96, 96),
                                              Gdiplus::Color(255, r, g, b),
                                              Gdiplus::Color(255, (BYTE)(r / 3), (BYTE)(g / 3), (BYTE)(b / 3)));
            gg.FillRectangle(&grad, 0, 0, 96, 96);
            CLSID pngClsid{};
            UINT count = 0, sz = 0;
            Gdiplus::GetImageEncodersSize(&count, &sz);
            std::string buf(sz, '\0');
            auto* enc = reinterpret_cast<Gdiplus::ImageCodecInfo*>(&buf[0]);
            Gdiplus::GetImageEncoders(count, sz, enc);
            for (UINT i = 0; i < count; ++i) {
                if (wcscmp(enc[i].MimeType, L"image/png") == 0) {
                    pngClsid = enc[i].Clsid;
                    break;
                }
            }
            bmp.Save(path.c_str(), &pngClsid, nullptr);
        };
        std::wstring cov1 = suitDir + L"\\cov1.png";
        std::wstring cov2 = suitDir + L"\\cov2.png";
        std::wstring cov3 = suitDir + L"\\cov3.png";
        std::wstring cov4 = suitDir + L"\\cov4.png";
        makeTileArt(cov1, 62, 124, 134);   // Harbor teal
        makeTileArt(cov2, 74, 132, 98);    // Moss green
        makeTileArt(cov3, 72, 108, 152);   // Steel blue
        makeTileArt(cov4, 110, 128, 150);  // Slate

        std::string suiteLrc =
            "[00:10.00] Harbor lights reflect along the quay\n"
            "[00:16.00] Midnight ferries drifting out to sea\n"
            "[00:22.00] Cool salt air across the dashboard chrome\n"
            "[00:29.00] Passing buoys glow as waves subside\n"
            "[00:36.00] Quiet highways open wide\n"
            "[00:48.00] Every mile is leading slowly home\n"
            "[00:55.00] Soft Rhodes chords drift through the evening air as the last of the rain fades into the sea\n";
        std::wstring suiteTrackB = suitDir + L"\\seven_goblins.flac";
        std::wstring suiteLrcPath = suitDir + L"\\seven_goblins.lrc";
        {
            std::ofstream f(suiteLrcPath, std::ios::binary | std::ios::trunc);
            f << suiteLrc;
        }

        View sv;
        sv.SetUserName(L"Bailey");
        sv.SetLyricsDir(suitDir);

        auto mkTrack = [&](const std::wstring& p, const std::wstring& ti, const std::wstring& ar,
                           const std::wstring& ge, const std::wstring& art, int bpm, int dur, const std::wstring& al) {
            TrackItem tr;
            tr.path = p;
            tr.title = ti;
            tr.artist = ar;
            tr.genre = ge;
            tr.art = art;
            tr.bpm = bpm;
            tr.duration = dur;
            tr.album = al;
            return tr;
        };

        TrackItem t1 = mkTrack(suiteTrackB, L"Seven Goblins", L"Masayoshi Takanaka", L"Jazz Fusion", cov1, 137, 192, L"The Rainbow Goblins");
        TrackItem t2 = mkTrack(L"C:\\Suite\\dolphins.flac", L"Dolphins in the Sky", L"Kingo Hamada", L"City Pop", cov2, 112, 245, L"Midnight Cruisin'");
        TrackItem t3 = mkTrack(L"C:\\Suite\\windy.flac", L"Windy Summer", L"Anri", L"City Pop", cov3, 118, 248, L"Timely!!");
        TrackItem t4 = mkTrack(L"C:\\Suite\\tokyo.flac", L"Tokyo Reggie", L"Masayoshi Takanaka", L"Jazz Fusion", cov4, 128, 258, L"On Guitar");
        TrackItem t5 = mkTrack(L"C:\\Suite\\blue.flac", L"Blue Lagoon", L"Masayoshi Takanaka", L"Jazz Fusion", cov1, 124, 377, L"Jolly Jive");
        TrackItem t6 = mkTrack(L"C:\\Suite\\remember.flac", L"Remember Summer Days", L"Anri", L"City Pop", cov2, 115, 294, L"Timely!!");

        sv.library.lists.push_back({L"DJ", L"dj", {t1, t2, t3}});
        sv.library.lists.push_back({L"Daily Mix 1", L"daily", {t1, t2, t3, t4, t5}, L"Masayoshi Takanaka, Kingo Hamada and more"});
        sv.library.lists.push_back({L"Daily Mix 2", L"daily", {t2, t3, t1}, L"Anri, Kingo Hamada and more"});
        sv.library.lists.push_back({L"Daily Mix 3", L"daily", {t3, t4, t6}, L"Tatsuro Yamashita, Anri and more"});
        sv.library.lists.push_back({L"Daily Mix 4", L"daily", {t4, t5, t1}, L"Casiopea, Masayoshi Takanaka and more"});
        sv.library.lists.push_back({L"Daily Mix 5", L"daily", {t5, t6, t2}, L"Taeko Onuki, Kingo Hamada and more"});
        sv.library.lists.push_back({L"Chill Mix", L"mood", {t2, t4}, L"Warm late-night groove"});
        sv.library.lists.push_back({L"Focus Mix", L"mood", {t1, t5}, L"Instrumental fusion"});
        sv.library.lists.push_back({L"Calm Mix", L"mood", {t2, t3}, L"Calm coastal glow"});
        sv.library.lists.push_back({L"Late Night Mix", L"mood", {t1, t4}, L"Late night drive"});
        sv.library.lists.push_back({L"Energetic Mix", L"mood", {t3, t6}, L"Bright guitar & synth"});
        sv.library.lists.push_back({L"Harbor Mix", L"mood", {t4, t6}, L"Evening breeze"});
        sv.library.lists.push_back({L"Slow Mix", L"mood", {t1, t3}, L"Quiet evening pace"});
        sv.library.lists.push_back({L"Coastal Mix", L"mood", {t2, t5}, L"Late drive classics"});
        sv.library.lists.push_back({L"Recently played", L"recent", {t1, t3, t2, t4, t5, t6}});
        sv.library.lists.push_back({L"Your songs", L"library", {t1, t2, t3, t4, t5, t6}});
        sv.library.lists.push_back({L"Night Drive", L"user", {t2, t3}});

        sv.SetOutputs(L"WASAPI: Speakers (Realtek(R) Audio)",
                      {L"WASAPI: Speakers (Realtek(R) Audio)", L"WASAPI: Headphones (WH-1000XM5)",
                       L"WASAPI: Living Room DAC (USB Audio)"});
        sv.SetLikes({suiteTrackB});

        // 1. Ember-role pixel audit at 1280x800 when stopped/unliked/default output: ZERO Ember pixels outside roles.
        {
            View auditView = sv;
            auditView.SetLikes({});
            auditView.SetNowPlaying({L"C:\\Suite\\dolphins.flac", L"Dolphins in the Sky", L"Kingo Hamada", 0.0, 245.0, 0, 0.72f});
            auto auditPx = RenderPixels(auditView, 1280, 800);
            auto isEmber = [](uint32_t px) {
                int r = (px >> 16) & 0xff, g = (px >> 8) & 0xff, b = px & 0xff;
                return std::abs(r - 232) <= 4 && std::abs(g - 118) <= 4 && std::abs(b - 92) <= 4;
            };
            int emberCount = 0;
            for (int y = 0; y < 800; ++y) {
                for (int x = 0; x < 1280; ++x) {
                    if (isEmber(auditPx[(size_t)y * 1280 + (size_t)x]))
                        ++emberCount;
                }
            }
            CHECK(emberCount == 0);
        }

        // 2. Render 1280x800 Home, validate geometry and measure Paint timing
        sv.SetNowPlaying({suiteTrackB, L"Seven Goblins", L"Masayoshi Takanaka", 52.0, 192.0, 2, 0.72f});
        sv.SetQueue(L"Daily Mix 1", {{t2, false}, {t3, false}}, {{t4, false}});
        {
            LARGE_INTEGER freq{}, t0{}, t1{};
            QueryPerformanceFrequency(&freq);
            QueryPerformanceCounter(&t0);
            Render(sv, folder + L"\\spotify_home.png", 1280, 800);
            QueryPerformanceCounter(&t1);
            double ms1280 = (double)(t1.QuadPart - t0.QuadPart) * 1000.0 / (double)freq.QuadPart;
            printf("[test_ui] spotify_home 1280x800 paint_ms=%.2f\n", ms1280);
        }
        CHECK(!sv.effective_library_collapsed());
        CHECK(sv.top_bar_rect().top == 8 && sv.top_bar_rect().right == 1280 - 8);
        CHECK(sv.home_btn_rect().right < sv.search_rect().left);
        CHECK(sv.back_btn_rect().right <= sv.forward_btn_rect().left);
        CHECK(sv.search_rect().right < sv.avatar_rect().left);
        CHECK(sv.home_show_all_rects().size() >= 2);
        {
            // "Show all" must not throw the page back to the top
            View scrolled = sv;
            Render(scrolled, folder + L"\\home_before_show_all.png", 1280, 800);
            scrolled.Wheel(-300);
            Render(scrolled, folder + L"\\home_before_show_all.png", 1280, 800);
            int before = scrolled.scroll();
            CHECK(before > 0);
            if (!scrolled.home_show_all_rects().empty()) {
                RECT link = scrolled.home_show_all_rects()[0];
                Action none;
                CHECK(scrolled.Click((link.left + link.right) / 2, (link.top + link.bottom) / 2, &none));
                CHECK(scrolled.expanded_shelf() >= 0);
                Render(scrolled, folder + L"\\home_after_show_all.png", 1280, 800);
                CHECK(scrolled.scroll() == before);
            }
        }
        CHECK(sv.library_chip_rects().size() == 4);
        CHECK(!IsRectEmpty(&sv.library_sort_rect()) && !IsRectEmpty(&sv.library_search_btn_rect()));
        // Check zero Ember on default avatar circle
        {
            auto homePx = RenderPixels(sv, 1280, 800);
            RECT av = sv.avatar_rect();
            int avEmber = 0;
            for (int y = av.top; y < av.bottom; ++y) {
                for (int x = av.left; x < av.right; ++x) {
                    uint32_t px = homePx[(size_t)y * 1280 + (size_t)x];
                    int r = (px >> 16) & 0xff, g = (px >> 8) & 0xff, b = px & 0xff;
                    if (std::abs(r - 232) <= 4 && std::abs(g - 118) <= 4 && std::abs(b - 92) <= 4)
                        ++avEmber;
                }
            }
            CHECK(avEmber == 0);
        }

        // 3. Test Library chips (Playlists / Albums / Artists / Mixes), sort toggle, inline search & Album/Artist pages
        {
            View lv = sv;
            RenderPixels(lv, 1280, 800);
            Action a;
            // Playlists chip
            RECT cPlaylists = lv.library_chip_rects()[0];
            CHECK(lv.Click((cPlaylists.left + cPlaylists.right) / 2, (cPlaylists.top + cPlaylists.bottom) / 2, &a));
            CHECK(lv.library_filter() == View::LibraryFilter::Playlists);
            RenderPixels(lv, 1280, 800);
            CHECK(lv.library_row_rects().size() >= 2);
            // Click Playlists again toggles back to All
            cPlaylists = lv.library_chip_rects()[0];
            CHECK(lv.Click((cPlaylists.left + cPlaylists.right) / 2, (cPlaylists.top + cPlaylists.bottom) / 2, &a));
            CHECK(lv.library_filter() == View::LibraryFilter::All);

            // Albums chip + click first Album row opens Album page
            RenderPixels(lv, 1280, 800);
            RECT cAlbums = lv.library_chip_rects()[1];
            CHECK(lv.Click((cAlbums.left + cAlbums.right) / 2, (cAlbums.top + cAlbums.bottom) / 2, &a));
            CHECK(lv.library_filter() == View::LibraryFilter::Albums);
            RenderPixels(lv, 1280, 800);
            CHECK(!lv.library_row_rects().empty());
            RECT alRow = lv.library_row_rects()[0];
            CHECK(lv.Click((alRow.left + alRow.right) / 2, (alRow.top + alRow.bottom) / 2, &a));
            CHECK(lv.page() == View::Page::Album && !lv.current_album().empty());
            RenderPixels(lv, 1280, 800);

            // Artists chip + click Artist row opens Artist page
            RECT cArtists = lv.library_chip_rects()[2];
            CHECK(lv.Click((cArtists.left + cArtists.right) / 2, (cArtists.top + cArtists.bottom) / 2, &a));
            CHECK(lv.library_filter() == View::LibraryFilter::Artists);
            RenderPixels(lv, 1280, 800);
            CHECK(!lv.library_row_rects().empty());
            RECT arRow = lv.library_row_rects()[0];
            CHECK(lv.Click((arRow.left + arRow.right) / 2, (arRow.top + arRow.bottom) / 2, &a));
            CHECK(lv.page() == View::Page::Artist && !lv.current_artist().empty());

            // Mixes chip + sort toggle + library search filter
            RECT cMixes = lv.library_chip_rects()[3];
            CHECK(lv.Click((cMixes.left + cMixes.right) / 2, (cMixes.top + cMixes.bottom) / 2, &a));
            CHECK(lv.library_filter() == View::LibraryFilter::Mixes);
            RECT sortRc = lv.library_sort_rect();
            CHECK(lv.library_sort() == View::LibrarySort::Recents);
            CHECK(lv.Click((sortRc.left + sortRc.right) / 2, (sortRc.top + sortRc.bottom) / 2, &a));
            CHECK(lv.library_sort() == View::LibrarySort::Alphabetical);
            RECT lsb = lv.library_search_btn_rect();
            CHECK(lv.Click((lsb.left + lsb.right) / 2, (lsb.top + lsb.bottom) / 2, &a) && lv.library_search_open());
            CHECK(lv.TypeLibraryChar(L'd'));
            CHECK(lv.library_query() == L"d");
            CHECK(lv.KeyDown(VK_ESCAPE, &a) && !lv.library_search_open() && lv.library_query().empty());
        }

        // 4. spotify_playlist.png (Daily Mix 1 with 2x2 mosaic, action row, track table, playing Ember highlight)
        {
            View pv = sv;
            pv.OpenPlaylistPage(1);
            Render(pv, folder + L"\\spotify_playlist.png", 1280, 800);
            CHECK(pv.page() == View::Page::Playlist);
            CHECK(!IsRectEmpty(&pv.playlist_play_rect()));
            CHECK(!IsRectEmpty(&pv.playlist_shuffle_rect()));
            CHECK(!IsRectEmpty(&pv.playlist_save_rect()));
            CHECK(!IsRectEmpty(&pv.playlist_more_rect()));
            Action ma;
            RECT mrBtn = pv.playlist_more_rect();
            CHECK(pv.Click((mrBtn.left + mrBtn.right) / 2, (mrBtn.top + mrBtn.bottom) / 2, &ma) && pv.menu_open());
        }

        // 5. spotify_nowplaying.png (Now Playing right panel at 1280x800)
        {
            View nv = sv;
            RenderPixels(nv, 1280, 800);
            Action a;
            RECT nb = nv.now_view_btn_rect();
            CHECK(nv.Click((nb.left + nb.right) / 2, (nb.top + nb.bottom) / 2, &a) && nv.now_view_open());
            Render(nv, folder + L"\\spotify_nowplaying.png", 1280, 800);
            CHECK(nv.main_rect().right == nv.now_view_rect().left - 8);
            const RECT panel = nv.now_view_rect();
            CHECK(!nv.mini_player_open());
            CHECK(nv.MiniPlayerHit({326, 24}).type == Action::None);
            CHECK(!nv.Click(panel.right - 26, panel.top + 26, &a));
            RECT vol = nv.volume_rect();
            POINT mini{vol.left - 48, (vol.top + vol.bottom) / 2};
            nv.MouseMove(mini.x, mini.y);
            Render(nv, folder + L"\\mini_player_bar.png", 1280, 800);
            CHECK(nv.Click(mini.x, mini.y, &a));
            CHECK(a.type == Action::OpenMiniPlayer && nv.now_view_open());
            CHECK(!nv.mini_player_open());  // A failed window creation leaves the main player usable.
            nv.SetMiniPlayerOpen(true);
            CHECK(nv.mini_player_open());
            CHECK(nv.Click(mini.x, mini.y, &a) && a.type == Action::None);
            CHECK(nv.MiniPlayerHit({124, 72}).type == Action::Previous);
            CHECK(nv.MiniPlayerHit({164, 72}).type == Action::TogglePlay);
            CHECK(nv.MiniPlayerHit({204, 72}).type == Action::Next);
            nv.SetNowPlaying({});
            CHECK(nv.MiniPlayerHit({223, 99}).type == Action::None);
            NowPlaying miniTrack;
            miniTrack.title = L"Mini-player test";
            miniTrack.duration = 180;
            nv.SetNowPlaying(miniTrack);
            a = nv.MiniPlayerHit({223, 99});
            CHECK(a.type == Action::Seek && a.position == 90);
            CHECK(nv.MiniPlayerHit({326, 24}).type == Action::RestoreMainWindow);
            nv.SetMiniPlayerOpen(false);
            CHECK(!nv.mini_player_open() && nv.now_view_open());
            CHECK(nv.MiniPlayerHit({164, 72}).type == Action::None);
            CHECK(!IsRectEmpty(&nv.now_view_close_rect()));
            CHECK(!IsRectEmpty(&nv.now_view_heart_rect()));
            CHECK(!IsRectEmpty(&nv.now_view_about_rect()));
            CHECK(!IsRectEmpty(&nv.now_view_next_queue_rect()));
            CHECK(!IsRectEmpty(&nv.now_view_open_queue_rect()));
        }

        // 6. spotify_connect.png (Connect panel at 1280x800 with Ember current device + Select another device)
        {
            View cv = sv;
            RenderPixels(cv, 1280, 800);
            Action a;
            RECT db = cv.device_btn_rect();
            CHECK(cv.Click((db.left + db.right) / 2, (db.top + db.bottom) / 2, &a) && cv.connect_open());
            Render(cv, folder + L"\\spotify_connect.png", 1280, 800);
            auto connPx = RenderPixels(cv, 1280, 800);
            RECT cp = cv.connect_panel_rect();
            CHECK(!IsRectEmpty(&cp) && cp.right == 1280 - 8 && cv.main_rect().right == cp.left - 8);
            CHECK(!IsRectEmpty(&cv.connect_close_rect()));
            CHECK(cv.device_current_friendly() == L"Speakers (Realtek(R) Audio)");
            CHECK(cv.device_other_friendly().size() == 2);
            // Current device card in upper part of Connect panel contains Ember pixels
            int connCurEmber = 0;
            for (int y = cp.top + 56; y < cp.top + 145; ++y) {
                for (int x = cp.left + 12; x < cp.right - 12; ++x) {
                    uint32_t px = connPx[(size_t)y * 1280 + (size_t)x];
                    int r = (px >> 16) & 0xff, g = (px >> 8) & 0xff, b = px & 0xff;
                    if (std::abs(r - 232) <= 4 && std::abs(g - 118) <= 4 && std::abs(b - 92) <= 4)
                        ++connCurEmber;
                }
            }
            CHECK(connCurEmber > 15);
        }

        // 7. Full-screen synced lyrics with cover art at 1280x800
        {
            View lv = sv;
            lv.OpenPlaylistPage(1);
            RenderPixels(lv, 1280, 800);
            Action a;
            RECT lb = lv.lyrics_btn_rect();
            CHECK(lv.Click((lb.left + lb.right) / 2, (lb.top + lb.bottom) / 2, &a) && lv.lyrics_open());
            Render(lv, folder + L"\\lyrics_fullscreen_synced.png", 1280, 800);
            CHECK(lv.has_lyrics() && !lv.lyrics().plain);
            CHECK(lv.active_lyric_line() >= 0 &&
                  lv.lyrics().lines[lv.active_lyric_line()].text == L"Every mile is leading slowly home");
            CHECK(lv.lyric_line_alpha(lv.active_lyric_line()) == 255);
            CHECK(!IsRectEmpty(&lv.lyrics_close_rect()));
            CHECK(IsRectEmpty(&lv.sidebar_rect()) && IsRectEmpty(&lv.top_bar_rect()));
            CHECK(lv.KeyDown(VK_ESCAPE, &a) && !lv.lyrics_open() && lv.page() == View::Page::Playlist);
        }

        // 8. spotify_narrow.png (900x720 narrow window -> automatic 72px cover-only rail + paint time)
        {
            View nv = sv;
            LARGE_INTEGER freq{}, t0{}, t1{};
            QueryPerformanceFrequency(&freq);
            QueryPerformanceCounter(&t0);
            Render(nv, folder + L"\\spotify_narrow.png", 900, 720);
            QueryPerformanceCounter(&t1);
            double ms900 = (double)(t1.QuadPart - t0.QuadPart) * 1000.0 / (double)freq.QuadPart;
            printf("[test_ui] spotify_narrow 900x720 paint_ms=%.2f\n", ms900);
            CHECK(nv.effective_library_collapsed());
            CHECK(nv.sidebar_rect().right - nv.sidebar_rect().left == 72);
            CHECK(IsRectEmpty(&nv.library_sort_rect()));
            CHECK(nv.library_chip_rects().empty());
            CHECK(!nv.library_row_rects().empty());
            CHECK(nv.main_rect().right == 900 - 8);
            CHECK(nv.now_bar_rect().right == 900 - 8);
            RECT vol = nv.volume_rect();
            CHECK(vol.right - vol.left < 100);
            RECT sleep = nv.sleep_btn_rect(), lyrics = nv.lyrics_btn_rect(), queue = nv.queue_btn_rect();
            RECT device = nv.device_btn_rect(), nowView = nv.now_view_btn_rect();
            CHECK(!IsRectEmpty(&sleep) && !IsRectEmpty(&lyrics) && !IsRectEmpty(&queue) &&
                  !IsRectEmpty(&device) && !IsRectEmpty(&nowView) && !IsRectEmpty(&vol));
            CHECK(nv.repeat_rect().right < sleep.left && sleep.right < lyrics.left && lyrics.right < queue.left &&
                  queue.right < device.left && device.right < nowView.left && nowView.right < vol.left - 62);
            Action a;
            CHECK(nv.Click(vol.left - 48, (vol.top + vol.bottom) / 2, &a) && a.type == Action::OpenMiniPlayer);
            CHECK(nv.Click((lyrics.left + lyrics.right) / 2, (lyrics.top + lyrics.bottom) / 2, &a) && nv.lyrics_open());
            Render(nv, folder + L"\\lyrics_fullscreen_narrow.png", 900, 720);
        }

        DeleteFileW(cov1.c_str());
        DeleteFileW(cov2.c_str());
        DeleteFileW(cov3.c_str());
        DeleteFileW(cov4.c_str());
        DeleteFileW(suiteLrcPath.c_str());
        RemoveDirectoryW(suitDir.c_str());
    }

    printf(failures ? "FAILED %d\n" : "ALL OK\n", failures);
    return failures ? 1 : 0;
}
