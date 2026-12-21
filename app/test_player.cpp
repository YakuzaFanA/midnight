// Queue, shuffle, repeat and session tests for Player, on a pretend Audio that only remembers what it was told.
#include "bundle.h"
#include "data_dir.h"
#include "player.h"
#include "media_controls.h"

#include <cstdio>
#include <random>
#include <set>

static std::wstring g_playing, g_next;
static int g_state;  // 0 stopped, 1 paused, 2 playing
static LONG g_serial;
static double g_position;
static int g_failures;
static DWORD g_uiThread;
static HANDLE g_tagRead, g_releaseTags;

static void SlowTags(TrackItem& track)
{
    if (GetCurrentThreadId() != g_uiThread) {
        SetEvent(g_tagRead);
        WaitForSingleObject(g_releaseTags, 5000);
    }
    track.artist = L"Tagged Artist";
    track.trackNumber = 3;
    track.discNumber = 2;
}

struct Audio::Impl {};
Audio::Audio() {}
Audio::~Audio() {}
bool Audio::Open(HWND, UINT, const std::wstring&, bool) { return true; }
void Audio::Close() {}
bool Audio::Play(const std::wstring& path, bool paused)
{
    g_next.clear();
    g_position = 0;
    ++g_serial;
    bool ok = path.find(L"missing") == std::wstring::npos;
    g_playing = ok ? path : L"";
    g_state = !ok ? 0 : paused ? 1 : 2;
    return ok;
}
bool Audio::SetNext(const std::wstring& path)
{
    g_next = path.find(L"missing") == std::wstring::npos ? path : L"";
    return g_next == path;
}
void Audio::Pause() { g_state = 1; }
void Audio::Resume() { g_state = 2; }
void Audio::Stop() { g_state = 0; g_playing.clear(); }
bool Audio::Playing() const { return g_state == 2; }
bool Audio::Paused() const { return g_state == 1; }
LONG Audio::Serial() const { return g_serial; }
double Audio::Position() const { return g_position; }
double Audio::Duration() const { return 200; }
bool Audio::SetPosition(double s) { g_position = s; return true; }
void Audio::SetVolume(float) {}
void Audio::SetCrossfade(double) {}
void Audio::SetSpectrumDelay(int) {}
void Audio::SetLevelling(bool) {}
void Audio::SetPreamp(float, bool) {}
void Audio::SetDither(bool) {}
void Audio::SetEqualizerShape(const std::array<float, kBands>&, const std::array<float, kBands>&, const std::array<int, kBands>&) {}
bool Audio::LevelDb(double&, bool&) const { return false; }
void Audio::ScanLibrary(std::vector<std::wstring>) {}
bool Audio::Scanning() const { return false; }
void Audio::SetLoudnessCache(const std::wstring&) {}
void Audio::SetEqualizer(bool, const std::array<float, kBands>&) {}
static bool g_exclusive = false;
static LPARAM g_outputSession = 0;
void Audio::SetExclusive(bool on) { g_exclusive = on; }
bool Audio::ExclusiveAvailable() const { return true; }
bool Audio::ExclusiveActive() const { return g_exclusive; }
bool Audio::PlayVoice(const std::wstring&) { return false; }
void Audio::StopVoice() {}
bool Audio::VoicePlaying() const { return false; }
double Audio::VoicePosition() const { return 0; }
void Audio::OnExclusiveDeviceChange(LPARAM session) { g_outputSession = session; }
std::vector<std::wstring> Audio::Devices() const { return {L"Headphones"}; }
std::wstring Audio::Device() const { return L""; }
bool Audio::SetDevice(const std::wstring&) { return true; }

#define CHECK(x)                                          \
    do {                                                  \
        if (!(x)) {                                       \
            printf("line %d failed: %s\n", __LINE__, #x); \
            ++g_failures;                                 \
        }                                                 \
    } while (0)

// Each test starts from nothing: no saved state on disk and nothing playing in the pretend Audio. Without it a test
// inherits the shuffle, repeat and playing song the one before it left, which changes from run to run.
static void FreshStart(const std::wstring& dir)
{
    DeleteFileW((dir + L"\\app_state.tsv").c_str());
    g_playing.clear();
    g_next.clear();
    g_state = 0;
}

static Playlist* Fill(Player& p, const wchar_t* name, std::vector<std::wstring> songs)
{
    Playlist* list = p.CreatePlaylist(name, true);
    list->AddList(songs);
    return list;
}

static void PlayIndex(Player& p, Playlist* list, int index)
{
    p.PlayItem(list->Item(index));
}

// What Midnight does for "Add to queue" (at the end) and "Play next" (behind the current song)
static void Queue(Player& p, Playlist* list, const wchar_t* song, bool next)
{
    int at = next ? p.current()->index + 1 : -1;
    if (auto item = list->Add(song, at))
        p.Queue().Add(item, next);
}

// The song ends by itself: Audio asks for the next one and moves on to it
static void SongEnds(Player& p)
{
    p.OnAudio((WPARAM)AudioEvent::NeedNext, g_serial);
    if (g_next.empty()) {
        g_state = 0;
        p.OnAudio((WPARAM)AudioEvent::Ended, g_serial);
        return;
    }
    g_playing = g_next;
    g_next.clear();
    ++g_serial;
    p.OnAudio((WPARAM)AudioEvent::Advanced, g_serial);
}

static std::wstring Env(const wchar_t* name)
{
    std::wstring value(32767, L'\0');
    value.resize(GetEnvironmentVariableW(name, &value[0], (DWORD)value.size()));
    return value;
}

static bool Exists(const std::wstring& path) { return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES; }

static std::string Read(const std::wstring& path)
{
    std::string text;
    if (FILE* f = _wfopen(path.c_str(), L"rb")) {
        char buffer[1024];
        text.assign(buffer, fread(buffer, 1, sizeof buffer, f));
        fclose(f);
    }
    return text;
}

// A packaged copy brings its own tools; the portable one also keeps its data beside itself
// Repeat one: the song starts again by itself, the Next button still moves on
static void TestRepeatOne(const std::wstring& dir)
{
    FreshStart(dir);
    Player p(dir);
    Playlist* list = Fill(p, L"one", {L"a.mp3", L"b.mp3"});
    p.SetShuffle(false);
    p.SetRepeat(true);
    p.SetRepeatOne(true);
    PlayIndex(p, list, 0);
    for (int i = 0; i < 3; ++i) {
        SongEnds(p);
        CHECK(p.current() && p.current()->index == 0);
    }
    Queue(p, list, L"c.mp3", true);
    SongEnds(p);
    CHECK(p.current()->index == 0);  // a queued song waits
    p.Next();
    CHECK(p.current()->path == L"c.mp3");
    p.SetRepeatOne(false);
    SongEnds(p);
    CHECK(p.current()->path == L"b.mp3");
}

static void TestBundledTools(const std::wstring& temp)
{
    const std::wstring app = temp + L"midnight-bundle-t\u00e9st", roaming = app + L"-appdata", own = app + L"\\data";
    const std::wstring normal = roaming + L"\\Midnight", earlier = roaming + L"\\AIMP-Spotify";
    for (const std::wstring& file : {own + L"\\engine_path.txt", own + L"\\no_dj", own + L"\\no_online", own + L"\\no_discord",
                                     normal + L"\\engine_path.txt", normal + L"\\no_dj", normal + L"\\no_online",
                                     normal + L"\\no_discord", earlier + L"\\likes.txt", app + L"\\portable.txt",
                                     app + L"\\python\\python.exe", app + L"\\bin\\midnight_taste.dll"})
        DeleteFileW(file.c_str());
    for (const std::wstring& folder : {normal, earlier})
        RemoveDirectoryW(folder.c_str());
    CreateDirectoryW(roaming.c_str(), nullptr);
    CreateDirectoryW(app.c_str(), nullptr);
    CreateDirectoryW((app + L"\\python").c_str(), nullptr);
    const std::wstring path = Env(L"PATH");
    SetEnvironmentVariableW(L"MIDNIGHT_DIR", nullptr);

    UseBundledTools(app, roaming);  // a developer's build: nothing bundled, nothing touched
    CHECK(Env(L"PATH") == path);
    CHECK(!Exists(normal + L"\\engine_path.txt"));

    // a download without Python: the engine DLL in bin is enough to set it up
    CreateDirectoryW((app + L"\\bin").c_str(), nullptr);
    fclose(_wfopen((app + L"\\bin\\midnight_taste.dll").c_str(), L"wb"));
    UseBundledTools(app, roaming);
    CHECK(Env(L"PATH") == app + L"\\bin;" + app + L"\\python;" + app + L"\\ffmpeg;" + path);
    CHECK(Exists(normal + L"\\engine_path.txt"));
    for (const wchar_t* file : {L"\\engine_path.txt", L"\\no_dj", L"\\no_online", L"\\no_discord"})
        DeleteFileW((normal + file).c_str());
    DeleteFileW((app + L"\\bin\\midnight_taste.dll").c_str());
    SetEnvironmentVariableW(L"PATH", path.c_str());

    fclose(_wfopen((app + L"\\python\\python.exe").c_str(), L"wb"));
    UseBundledTools(app, roaming);  // installed by Setup
    CHECK(Env(L"PATH") == app + L"\\bin;" + app + L"\\python;" + app + L"\\ffmpeg;" + path);
    CHECK(Env(L"MIDNIGHT_DIR").empty());
    CHECK(Read(normal + L"\\engine_path.txt").find("midnight-bundle-t\xc3\xa9st\\engine\n") != std::string::npos);
    CHECK(Exists(normal + L"\\no_dj"));
    CHECK(Exists(normal + L"\\no_online") && Exists(normal + L"\\no_discord"));  // a new person starts with both off
    for (const wchar_t* flag : {L"\\no_dj", L"\\no_online", L"\\no_discord"})
        DeleteFileW((normal + flag).c_str());
    UseBundledTools(app, roaming);  // a later start leaves the person's choices alone
    CHECK(!Exists(normal + L"\\no_dj") && !Exists(normal + L"\\no_online") && !Exists(normal + L"\\no_discord"));

    // A portable copy never touches the installed copy's data, not even to move an older folder
    SetEnvironmentVariableW(L"PATH", path.c_str());
    DeleteFileW((normal + L"\\engine_path.txt").c_str());
    RemoveDirectoryW(normal.c_str());
    CreateDirectoryW(earlier.c_str(), nullptr);
    fclose(_wfopen((earlier + L"\\likes.txt").c_str(), L"wb"));
    fclose(_wfopen((app + L"\\portable.txt").c_str(), L"wb"));
    UseBundledTools(app, roaming);
    CHECK(Env(L"MIDNIGHT_DIR") == own);
    CHECK(Exists(own + L"\\engine_path.txt"));
    CHECK(Exists(earlier + L"\\likes.txt"));
    CHECK(!Exists(normal));
    SetEnvironmentVariableW(L"MIDNIGHT_DIR", nullptr);
    SetEnvironmentVariableW(L"PATH", path.c_str());
    DeleteFileW((earlier + L"\\likes.txt").c_str());
    RemoveDirectoryW(earlier.c_str());
}

// Saved things live in Midnight's own folder; an older version's folder is moved there, not lost
static void TestDataFolder(const std::wstring& temp)
{
    const std::wstring roaming = temp + L"midnight-roaming-test";
    const std::wstring mine = roaming + L"\\Midnight", earlier = roaming + L"\\AIMP-Spotify";
    SetEnvironmentVariableW(L"MIDNIGHT_DIR", nullptr);
    for (const std::wstring& file : {mine + L"\\likes.txt", earlier + L"\\likes.txt"})
        DeleteFileW(file.c_str());
    for (const std::wstring& folder : {mine, earlier, roaming})
        RemoveDirectoryW(folder.c_str());

    CreateDirectoryW(roaming.c_str(), nullptr);
    CHECK(DataDirectory(roaming) == mine);  // a new person: nothing is made yet
    CHECK(!Exists(mine));

    CreateDirectoryW(earlier.c_str(), nullptr);
    fclose(_wfopen((earlier + L"\\likes.txt").c_str(), L"wb"));
    CHECK(DataDirectory(roaming) == mine);  // moved, with what was inside
    CHECK(Exists(mine + L"\\likes.txt"));
    CHECK(!Exists(earlier));

    CreateDirectoryW(earlier.c_str(), nullptr);
    CHECK(DataDirectory(roaming) == mine);  // both there: Midnight's own wins, the other is left alone
    CHECK(Exists(earlier));

    // An empty Midnight folder (made by something else) must not hide the older folder's data
    DeleteFileW((mine + L"\\likes.txt").c_str());
    CreateDirectoryW(mine.c_str(), nullptr);
    fclose(_wfopen((earlier + L"\\likes.txt").c_str(), L"wb"));
    CHECK(DataDirectory(roaming) == mine);
    CHECK(Exists(mine + L"\\likes.txt"));
    CHECK(!Exists(earlier));
    CreateDirectoryW(earlier.c_str(), nullptr);

    // A junction named Midnight points at somebody's chosen data folder: it stays, and the older folder is not moved over it
    {
        const std::wstring target = roaming + L"\\junction-target";
        DeleteFileW((mine + L"\\likes.txt").c_str());
        RemoveDirectoryW(mine.c_str());
        CreateDirectoryW(target.c_str(), nullptr);
        fclose(_wfopen((target + L"\\kept.txt").c_str(), L"wb"));
        _wsystem((L"cmd /c mklink /J \"" + mine + L"\" \"" + target + L"\" >nul").c_str());
        if (Exists(mine)) {
            CHECK(DataDirectory(roaming) == mine);
            CHECK(Exists(target + L"\\kept.txt"));
            CHECK(Exists(earlier));  // not moved over the link
        }
        RemoveDirectoryW(mine.c_str());  // removes the link only
        DeleteFileW((target + L"\\kept.txt").c_str());
        RemoveDirectoryW(target.c_str());
    }

    SetEnvironmentVariableW(L"MIDNIGHT_DIR", L"C:\\somewhere");
    CHECK(DataDirectory(roaming) == L"C:\\somewhere");
    SetEnvironmentVariableW(L"MIDNIGHT_DIR", nullptr);
    DeleteFileW((mine + L"\\likes.txt").c_str());
    for (const std::wstring& folder : {mine, earlier, roaming})
        RemoveDirectoryW(folder.c_str());
}

// Thousands of random queue and playback operations in a row (fixed seed): it must never crash, and what plays must be a
// song that is in the list or the queue
static void TestRandomOperations(const std::wstring& dir)
{
    for (unsigned seed : {1u, 2u, 3u}) {
        std::mt19937 rng(seed);
        FreshStart(dir);
        Player p(dir);
        std::vector<std::wstring> songs;
        for (int i = 0; i < 40; ++i)
            songs.push_back(i % 9 == 4 ? L"missing-" + std::to_wstring(i) : L"song-" + std::to_wstring(i));
        Playlist* list = Fill(p, L"Random", songs);
        std::set<std::wstring> everAdded(songs.begin(), songs.end());  // the only songs that may ever play
        everAdded.insert(L"queued");
        int played = 0;
        for (int step = 0; step < 20000; ++step) {
            const int count = list->Count();
            switch (rng() % 14) {
            case 0: if (count) PlayIndex(p, list, (int)(rng() % count)); break;
            case 1: p.Next(); break;
            case 2: p.Previous(); break;
            case 3: p.TogglePlay(); break;
            case 4: p.SetShuffle(rng() % 2); break;
            case 5: p.SetRepeat(rng() % 2); break;
            case 6: case 7:
                if (p.current()) {  // as the app does it: the new song's place is clamped to the end of the list
                    const bool next = rng() % 2;
                    const int at = next ? p.current()->index + 1 : -1;
                    if (auto item = list->Add(L"queued", at))
                        p.Queue().Add(item, next);
                }
                break;
            case 8: case 9: SongEnds(p); break;
            case 10: if (count > 1) list->RemoveAt((int)(rng() % count)); break;
            case 11: if (rng() % 50 == 0) list->Clear(); break;
            case 12: {
                std::wstring added = L"added-" + std::to_wstring(step);
                everAdded.insert(added);
                list->Add(added, count ? (int)(rng() % (count + 1)) : -1);
                break;
            }
            default: p.ApplySettings(); p.RefreshNext(); break;
            }
            CHECK(g_state >= 0 && g_state <= 2);
            CHECK(g_state == 0 || !g_playing.empty());
            CHECK(g_playing.find(L"missing") == std::wstring::npos);
            CHECK(g_playing.empty() || everAdded.count(g_playing));  // never a song nobody added
            played += g_state == 2;
        }
        CHECK(played > 1000);  // it really did play for much of the time, so the checks above looked at something
    }  // Fill already gave the list to the player, which frees it
}

int main()
{
    wchar_t temp[MAX_PATH];
    GetTempPathW(MAX_PATH, temp);
    std::wstring dir = std::wstring(temp) + L"midnight-player-test";
    CreateDirectoryW(dir.c_str(), nullptr);
    DeleteFileW((dir + L"\\app_state.tsv").c_str());
    TestRepeatOne(dir);
    TestBundledTools(temp);
    TestDataFolder(temp);
    TestRandomOperations(dir);
    {
        g_uiThread = GetCurrentThreadId();
        g_tagRead = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        g_releaseTags = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        const std::wstring home = dir + L"\\home.tsv";
        CHECK(AtomicWriteBytes(home, "P\tLibrary\tlibrary\n"
                                    "T\tscanned.mp3\tScanned title\tScanned artist\t\t0\t0\t\tScanned album\n"));
        Player p(dir, SlowTags);
        CHECK(!p.settings.exclusive);
        p.OnAudio((WPARAM)AudioEvent::ExclusiveDeviceChanged, 17);
        CHECK(g_outputSession == 17);
        Playlist* list = Fill(p, L"Unscanned", {L"C:\\test-music\\unscanned.mp3"});
        midnight::PlaylistItemPtr item = list->Item(0);
        CHECK(item != nullptr);
        CHECK(item->Info().artist.empty());
        bool scannedReady = true;
        auto scanned = p.Info(L"scanned.mp3", &scannedReady);
        CHECK(scanned.album == L"Scanned album" && !scannedReady && scanned.trackNumber == 0);
        CHECK(WaitForSingleObject(g_tagRead, 1000) == WAIT_OBJECT_0);
        bool ready = true;
        CHECK(p.Info(L"C:\\test-music\\unscanned.mp3", &ready).title == L"unscanned" && !ready);
        SetEvent(g_releaseTags);
        TrackItem tagged;
        for (ULONGLONG deadline = GetTickCount64() + 1000; !ready && GetTickCount64() < deadline;) {
            tagged = p.Info(L"C:\\test-music\\unscanned.mp3", &ready);
            if (!ready)
                Sleep(1);
        }
        CHECK(ready && tagged.artist == L"Tagged Artist");
        for (ULONGLONG deadline = GetTickCount64() + 1000; !scannedReady && GetTickCount64() < deadline;) {
            scanned = p.Info(L"scanned.mp3", &scannedReady);
            if (!scannedReady)
                Sleep(1);
        }
        CHECK(scannedReady && scanned.title == L"Scanned title" && scanned.artist == L"Scanned artist");
        CHECK(scanned.trackNumber == 3 && scanned.discNumber == 2);
        CHECK(p.Info(L"SCANNED.MP3", &scannedReady).trackNumber == 3 && scannedReady);
        DeleteFileW(home.c_str());
        CHECK(p.OutputDevice() == L"WASAPI: Windows Default");
        auto outputs = p.OutputDevices();
        CHECK(outputs.size() == 2 && outputs[0] == L"WASAPI: Windows Default" && outputs[1] == L"WASAPI: Headphones");
        CHECK(p.SetOutputDevice(L"WASAPI: Headphones") && p.settings.device == L"Headphones");
        CHECK(p.SetOutputDevice(L"WASAPI: Windows Default") && p.settings.device.empty());
    }
    CloseHandle(g_tagRead);
    CloseHandle(g_releaseTags);
    {
        FreshStart(dir);
        Player p(dir);
        View view;
        TrackItem first{L"opener", L"Opener"};
        first.album = L"Set";
        first.trackNumber = 1;
        TrackItem second = first;
        second.path = L"finale";
        second.discNumber = 2;
        view.SetLibrary({{{L"Library", L"library", {second, first}}}});
        view.OpenAlbumPage(first.album);
        PlaylistItem album;
        CHECK(view.ResolvePlaylist(View::kAlbumList, &album) == &album);
        std::vector<std::wstring> paths;
        for (const auto& track : album.tracks)
            paths.push_back(track.path);
        CHECK(p.PlayList(Fill(p, album.name.c_str(), std::move(paths))) && g_playing == first.path);
        SongEnds(p);
        CHECK(g_playing == second.path);
    }
    {
        FreshStart(dir);
        Player p(dir);
        Playlist* list = Fill(p, L"Mix \x2665", {L"a", L"b", L"c", L"d"});
        PlayIndex(p, list, 1);
        CHECK(g_playing == L"b" && p.State() == midnight::PlayerState::Playing);
        TrackItem playingInfo;
        CHECK(p.CurrentTrackInfo(playingInfo) && playingInfo.path == L"b" && playingInfo.duration == 200);

        // Queued songs play in the order they were added (and can be reordered), then the list carries on where it was
        Queue(p, list, L"q1", false);
        Queue(p, list, L"q2", false);
        Queue(p, list, L"first", true);
        CHECK(p.Queue().MoveAt(2, 1));  // order is now: first, q2, q1
        for (const wchar_t* expected : {L"first", L"q2", L"q1", L"c", L"d"}) {
            SongEnds(p);
            CHECK(g_playing == expected);
        }
        SongEnds(p);
        TrackItem stoppedInfo;
        CHECK(p.State() == midnight::PlayerState::Stopped && !p.CurrentTrackInfo(stoppedInfo));
        p.TogglePlay();
        CHECK(g_playing == L"d");
        p.SetRepeat(true);
        p.Next();
        CHECK(g_playing == L"a");
        p.SetRepeat(false);

        // The line-up follows a change made after the next song was already chosen
        p.OnAudio((WPARAM)AudioEvent::NeedNext, g_serial);
        CHECK(g_next == L"b");
        Queue(p, list, L"late", true);
        p.RefreshNext();
        CHECK(g_next == L"late");
        list->RemoveAt(p.current()->index + 1);
        p.RefreshNext();
        CHECK(g_next == L"b");
        p.OnAudio((WPARAM)AudioEvent::Advanced, g_serial - 1);  // about an older song
        CHECK(p.current()->path == L"a");

        // Previous restarts a song that has been playing a while
        p.Next();
        g_position = 30;
        p.Previous();
        CHECK(g_playing == L"b" && g_position == 0);
        p.Previous();
        CHECK(g_playing == L"a");
    }
    {
        FreshStart(dir);
        Player p(dir);  // songs that are gone are skipped; a list with none left stops instead of going round forever
        Playlist* list = Fill(p, L"Gone", {L"missing1", L"missing2", L"x", L"missing3"});
        PlayIndex(p, list, 0);
        CHECK(g_playing == L"x");
        SongEnds(p);
        CHECK(p.State() == midnight::PlayerState::Stopped);
        list = Fill(p, L"All gone", {L"missing1", L"missing2"});
        p.SetRepeat(true);
        PlayIndex(p, list, 0);
        CHECK(p.State() == midnight::PlayerState::Stopped);
        p.SetRepeat(false);
    }
    {
        FreshStart(dir);
        Player p(dir);
        std::vector<std::wstring> songs;
        for (int i = 0; i < 40; ++i)
            songs.push_back(L"s" + std::to_wstring(i));
        Playlist* list = Fill(p, L"Long", songs);
        PlayIndex(p, list, 5);
        p.SetShuffle(true);
        std::set<std::wstring> heard{g_playing};
        for (int i = 0; i < 39; ++i) {
            SongEnds(p);
            heard.insert(g_playing);
        }
        CHECK(heard.size() == 40);  // every song once
        p.SetShuffle(false);
        bool ordered = true;
        for (int i = 0; i < 40; ++i)
            ordered = ordered && list->items[i]->path == songs[i];
        CHECK(ordered);

        // Refilling the list that is playing, as Midnight does when a playlist is started again
        p.SetShuffle(true);
        list->Clear();
        list->AddList({L"n0", L"n1", L"n2"});
        PlayIndex(p, list, 2);
        CHECK(g_playing == L"n2" && list->shuffled && list->items[0]->path == L"n2");
        g_position = 42;
        p.settings.bands[3] = 4.0f;
        p.settings.levelling = false;
        p.settings.visualizerSync = -40;
        p.settings.exclusive = true;
        p.SetVolume(0.5f);
        p.Save();
    }
    {
        Player p(dir);  // the next run starts paused on the same song, and opens it only when Play is pressed
        g_playing.clear();
        g_state = 0;
        double at = p.Position();
        CHECK(p.current() && p.current()->path == L"n2" && at == 42 && p.State() == midnight::PlayerState::Paused && g_playing.empty());
        CHECK(p.settings.bands[3] == 4.0f && !p.settings.levelling && p.Volume() == 0.5f && p.settings.shuffle);
        CHECK(p.settings.visualizerSync == -40);
        CHECK(p.settings.exclusive);
        p.ApplySettings();
        CHECK(g_exclusive);
        p.TogglePlay();
        CHECK(g_playing == L"n2" && g_position == 42 && p.State() == midnight::PlayerState::Playing);
        p.Next();
        CHECK(g_playing == L"n0" || g_playing == L"n1");
    }
    {
        FreshStart(dir);
        Player p(dir);
        midnight::PlayerHost* host = &p;
        std::vector<std::pair<midnight::PlayerEvent, int>> events;
        p.onEvent = [&](midnight::PlayerEvent e, int param) { events.push_back({e, param}); };

        Playlist* list = Fill(p, L"Events", {L"a", L"b"});
        PlayIndex(p, list, 0);
        CHECK(!events.empty() && events[0].first == midnight::PlayerEvent::StreamStart);
        CHECK(events.back().first == midnight::PlayerEvent::StateChanged &&
              events.back().second == (int)midnight::PlayerState::Playing);

        events.clear();
        p.Tick();
        CHECK(events.size() == 1 && events[0].first == midnight::PlayerEvent::PositionTick);

        events.clear();
        CHECK(host->SetPosition(12.0));
        CHECK(events.size() == 1 && events[0].first == midnight::PlayerEvent::Seeked);

        events.clear();
        p.TagsReady();
        CHECK(events.size() == 2 &&
              events[0].first == midnight::PlayerEvent::TrackInfoChanged &&
              events[1].first == midnight::PlayerEvent::QueueChanged);

        events.clear();
        host->SetCrossfade(true);
        host->SetEqualizer(true);
        CHECK(host->Crossfade() && host->Equalizer());
        host->TogglePlay();
        CHECK(events.size() == 1 &&
              events[0].first == midnight::PlayerEvent::StateChanged &&
              events[0].second == (int)midnight::PlayerState::Paused);

        events.clear();
        host->Stop();
        CHECK(events.size() == 2 &&
              events[0].first == midnight::PlayerEvent::StreamEnd &&
              events[0].second == (midnight::kStreamEndOfPlaylist | midnight::kStreamEndOfQueue) &&
              events[1].first == midnight::PlayerEvent::StateChanged &&
              events[1].second == (int)midnight::PlayerState::Stopped);

        CHECK(host->PlayItem(list->Item(0)));
        CHECK(host->Pause());
        p.Save();
    }
    {
        Player p(dir);
        std::vector<midnight::PlayerEvent> events;
        p.onEvent = [&](midnight::PlayerEvent e, int) { events.push_back(e); };
        CHECK(p.State() == midnight::PlayerState::Paused);
        p.TogglePlay();
        CHECK(p.State() == midnight::PlayerState::Playing);
        CHECK(events.size() >= 2 &&
              events[0] == midnight::PlayerEvent::StreamStartSubtrack &&
              events[1] == midnight::PlayerEvent::StateChanged);
    }
    {
        // Tags or a cover read after the song started still reach Windows' media card
        TrackItem early;
        early.path = L"C:\\Music\\a.flac";
        early.title = L"a";
        TrackItem late = early;
        late.title = L"Real title";
        CHECK(media_controls::CardKey(early) != media_controls::CardKey(late));
        late = early;
        late.art = L"C:\\art\\a.jpg";
        CHECK(media_controls::CardKey(early) != media_controls::CardKey(late));
        CHECK(media_controls::CardKey(early) == media_controls::CardKey(TrackItem(early)));
    }
    {
        // Taking out the playing song, then one before it: Next still plays the song that came after it
        FreshStart(dir);
        Player p(dir);
        Playlist* list = Fill(p, L"Removed", {L"A", L"B", L"C", L"D"});
        PlayIndex(p, list, 1);
        list->RemoveAt(1);
        list->RemoveAt(0);
        p.Next();
        CHECK(g_playing == L"C");
    }
    {
        // The queue comes back after a restart, ahead of the rest of the list
        FreshStart(dir);
        {
            Player p(dir);
            Playlist* list = Fill(p, L"Queued", {L"A", L"B", L"C"});
            PlayIndex(p, list, 0);
            Queue(p, list, L"Q", false);
            Queue(p, list, L"B", false);  // a song that is in the list twice: the queued copy comes back
            p.Save();
        }
        Player p(dir);
        CHECK(p.Queue().items.size() == 2);
        p.TogglePlay();
        p.Next();
        CHECK(g_playing == L"Q");
        p.Next();
        CHECK(g_playing == L"B" && p.current()->index == 2);
        p.Next();
        CHECK(g_playing == L"B" && p.current()->index == 3);
    }
    DeleteFileW((dir + L"\\app_state.tsv").c_str());
    RemoveDirectoryW(dir.c_str());
    printf(g_failures ? "%d player checks failed\n" : "all player checks passed\n", g_failures);
    return g_failures != 0;
}
