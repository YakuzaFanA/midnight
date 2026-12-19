#include "ui_text.h"
#include "ui_host.h"
#include "launch.h"

#include <mmsystem.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <windowsx.h>
#include <algorithm>
#include <cmath>
#include <ctime>
#include <fstream>
#include <random>
#include <set>
#include <sstream>
#include <unordered_map>

namespace {

const wchar_t kMiniPlayerClass[] = L"MidnightMiniPlayer";
const int kFormWidth = 1180, kFormHeight = 780;
const ULONGLONG kSeekThrottleMs = 60;
HomeWindow* g_djWindow = nullptr;

std::ofstream OpenUiLog(const std::wstring& dir)
{
    if (dir.empty())
        return {};
    const std::wstring path = dir + L"\\ui.log";
    WIN32_FILE_ATTRIBUTE_DATA file{};
    if (GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &file) &&
        (file.nFileSizeHigh || file.nFileSizeLow > 1024 * 1024) &&
        !MoveFileExW(path.c_str(), (path + L".old").c_str(), MOVEFILE_REPLACE_EXISTING))
        return {};
    return std::ofstream(path, std::ios::app);
}

bool FileExists(const std::wstring& path)
{
    if (path.empty())
        return false;
    DWORD attr = GetFileAttributesW(path.c_str());
    return attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY);
}

void SetFlagFile(const std::wstring& path, bool present)
{
    if (path.empty())
        return;
    if (present) {
        HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file != INVALID_HANDLE_VALUE)
            CloseHandle(file);
    } else {
        DeleteFileW(path.c_str());
    }
}

std::wstring PlaylistItemPath(const midnight::PlaylistItemPtr& item)
{
    return item ? item->Path() : std::wstring();
}

std::vector<std::wstring> PickFileDialogPaths(HWND owner, const wchar_t* title, const wchar_t* filterLabel, const wchar_t* filterSpec,
                                              bool multiSelect, bool folders)
{
    std::vector<std::wstring> out;
    HRESULT coHr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    bool coOwned = (coHr == S_OK || coHr == S_FALSE);
    if (FAILED(coHr) && coHr != RPC_E_CHANGED_MODE)
        return out;

    IFileOpenDialog* dlg = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg))) && dlg) {
        DWORD opts = 0;
        if (SUCCEEDED(dlg->GetOptions(&opts))) {
            opts |= FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_NOCHANGEDIR;
            if (folders)
                opts |= FOS_PICKFOLDERS;
            else
                opts |= FOS_FILEMUSTEXIST;
            if (multiSelect)
                opts |= FOS_ALLOWMULTISELECT;
            dlg->SetOptions(opts);
        }
        if (title)
            dlg->SetTitle(title);
        if (!folders && filterLabel && filterSpec) {
            COMDLG_FILTERSPEC spec[1] = {{filterLabel, filterSpec}};
            dlg->SetFileTypes(1, spec);
            dlg->SetFileTypeIndex(1);
        }
        if (SUCCEEDED(dlg->Show(owner))) {
            auto readItem = [](IShellItem* item) -> std::wstring {
                PWSTR path = nullptr;
                std::wstring result;
                if (item && SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)) && path) {
                    result = path;
                    CoTaskMemFree(path);
                }
                return result;
            };
            if (multiSelect) {
                IShellItemArray* items = nullptr;
                if (SUCCEEDED(dlg->GetResults(&items)) && items) {
                    DWORD count = 0;
                    if (SUCCEEDED(items->GetCount(&count))) {
                        for (DWORD i = 0; i < count; ++i) {
                            IShellItem* item = nullptr;
                            if (SUCCEEDED(items->GetItemAt(i, &item)) && item) {
                                std::wstring p = readItem(item);
                                if (!p.empty())
                                    out.push_back(std::move(p));
                                item->Release();
                            }
                        }
                    }
                    items->Release();
                }
            } else {
                IShellItem* item = nullptr;
                if (SUCCEEDED(dlg->GetResult(&item)) && item) {
                    std::wstring p = readItem(item);
                    if (!p.empty())
                        out.push_back(std::move(p));
                    item->Release();
                }
            }
        }
        dlg->Release();
    }
    if (coOwned)
        CoUninitialize();
    return out;
}

}  // namespace

class WavPlayer {
public:
    ~WavPlayer() { Stop(); }

    // mix: the player to mix the line into, tried first (it works when exclusive mode holds the speakers)
    bool Start(const std::wstring& path, midnight::PlayerHost* mix = nullptr)
    {
        Stop();
        std::string bytes = ReadFileBytes(path);
        if (!ParseWavBytes(bytes, wav_) || wav_.pcm.size() > 64 * 1024 * 1024) {
            wav_ = {};
            return false;
        }
        if (mix && mix->PlayVoice(path)) {
            mix_ = mix;
            startTick_ = GetTickCount64();
            return true;
        }
        WAVEFORMATEX wfx{};
        wfx.wFormatTag = WAVE_FORMAT_PCM;
        wfx.nChannels = wav_.channels;
        wfx.nSamplesPerSec = wav_.sampleRate;
        wfx.nAvgBytesPerSec = wav_.avgBytesPerSec;
        wfx.nBlockAlign = wav_.blockAlign;
        wfx.wBitsPerSample = wav_.bitsPerSample;
        if (waveOutOpen(&out_, WAVE_MAPPER, &wfx, 0, 0, CALLBACK_NULL) != MMSYSERR_NOERROR) {
            out_ = nullptr;
            wav_ = {};
            return false;
        }
        hdr_ = {};
        hdr_.lpData = reinterpret_cast<LPSTR>(wav_.pcm.data());
        hdr_.dwBufferLength = (DWORD)wav_.pcm.size();
        if (waveOutPrepareHeader(out_, &hdr_, sizeof(hdr_)) != MMSYSERR_NOERROR) {
            Stop();
            return false;
        }
        prepared_ = true;
        if (waveOutWrite(out_, &hdr_, sizeof(hdr_)) != MMSYSERR_NOERROR) {
            Stop();
            return false;
        }
        startTick_ = GetTickCount64();
        return true;
    }

    bool IsDone() const
    {
        if (mix_)
            return !mix_->VoicePlaying();
        if (!out_)
            return true;
        if (hdr_.dwFlags & WHDR_DONE)
            return true;
        double maxSec = std::max(3.0, wav_.durationSeconds() + 5.0);
        return (GetTickCount64() - startTick_) / 1000.0 >= maxSec;
    }

    double CurrentLevel(double fallbackClock) const
    {
        if (mix_)
            return DjWavLevel(wav_, (size_t)(mix_->VoicePosition() * wav_.avgBytesPerSec));
        if (!out_)
            return DjSynthesizeLevel(fallbackClock);
        MMTIME mm{};
        mm.wType = TIME_BYTES;
        if (waveOutGetPosition(out_, &mm, sizeof(mm)) == MMSYSERR_NOERROR && mm.wType == TIME_BYTES)
            return DjWavLevel(wav_, mm.u.cb);
        return DjSynthesizeLevel(fallbackClock);
    }

    void Stop()
    {
        if (mix_) {
            mix_->StopVoice();
            mix_ = nullptr;
        }
        if (out_) {
            waveOutReset(out_);
            if (prepared_)
                waveOutUnprepareHeader(out_, &hdr_, sizeof(hdr_));
            waveOutClose(out_);
            out_ = nullptr;
        }
        prepared_ = false;
        hdr_ = {};
        wav_ = {};
    }

private:
    midnight::PlayerHost* mix_ = nullptr;
    HWAVEOUT out_ = nullptr;
    WAVEHDR hdr_{};
    bool prepared_ = false;
    WavData wav_;
    ULONGLONG startTick_ = 0;
};

HomeWindow::HomeWindow() : wav_(new WavPlayer()) {}
HomeWindow::~HomeWindow() = default;

void HomeWindow::Log(const char* what, HRESULT result)
{
    auto file = OpenUiLog(dir_);
    file << what << " failed: 0x" << std::hex << (unsigned)result << "\n";
}

bool HomeWindow::Install(midnight::AppHost* host, const std::wstring& dataDir)
{
    host_ = host;
    dir_ = dataDir;
    player_ = host_ ? host_->Player() : nullptr;
    if (!host_ || !player_)
        return false;
    view_.readAlbumTags = [this](TrackItem& track) {
        TrackItem tags;
        if (!host_->ReadTrackInfo(track.path, tags))
            return false;
        track.trackNumber = tags.trackNumber;
        track.discNumber = tags.discNumber;
        return true;
    };
    gdiplus_.reset(new GdiplusScope());
    if (DiscordWanted())
        presence_.reset(new discord::Presence());
    g_djWindow = this;
    if (!dir_.empty()) {
        SetFlagFile(dir_ + L"\\dj_set", false);
        WriteDjOff(true);
    }
    DjLine existing;
    if (ParseDjLine(ReadFileBytes(dir_ + L"\\dj_line.json"), 0, existing))
        lastLineId_ = existing.id;
    dj_.enabled = false;
    return true;
}

bool HomeWindow::QuestionOpen()
{
    HWND hwnd = window_ ? window_->Handle() : nullptr;
    return hwnd && !IsWindowEnabled(hwnd);
}

void HomeWindow::CheckEngineSync()
{
    // An open question or file picker is about a list at its current position: the lists wait until it is closed
    if (!syncProcess_ || QuestionOpen() || WaitForSingleObject(syncProcess_, 0) != WAIT_OBJECT_0)
        return;
    CloseHandle(syncProcess_);
    syncProcess_ = nullptr;
    view_.scanning = syncAgain_ && view_.scanning;
    Reload();  // the new songs' tags and covers from their files, the new covers and lyrics
    Repaint();
    if (syncAgain_) {
        syncAgain_ = false;
        StartEngineSync();
    }
}

void HomeWindow::Uninstall()
{
    CloseMiniPlayer(false);
    if (syncProcess_) {
        CloseHandle(syncProcess_);  // the scan itself carries on and finishes on its own
        syncProcess_ = nullptr;
    }
    StopPhoneSync();
    StopStats();
    StopDjTimer();
    CancelIntro(true);
    CloseDjProcess(false);
    CancelBreak(true);
    RestoreVolume();
    RestoreShuffle();
    SetDjSetMode(false);
    djPlaylistId_.clear();
    WriteDjOff(true);
    ReleaseDjModels();
    queuedCopies_.clear();
    if (g_djWindow == this)
        g_djWindow = nullptr;
    if (window_ && host_)
        host_->DetachWindow();
    window_ = nullptr;
    player_ = nullptr;
    host_ = nullptr;
    presence_.reset();  // clears the Discord status
    view_.ReleaseArt();  // the cached covers and fonts are GDI+ objects: free them before GDI+ shuts down
    gdiplus_.reset();
}

void HomeWindow::StartEngineSync()
{
    std::wstring engine = ReadFirstLine(dir_ + L"\\engine_path.txt");
    if (engine.empty())
        return;
    if (syncProcess_ && WaitForSingleObject(syncProcess_, 0) == WAIT_TIMEOUT) {
        syncAgain_ = true;  // one scan at a time; this one may have started before the new songs were saved
        return;
    }
    std::wstring command = PythonCommand(L"sync.py");
    STARTUPINFOW startup{sizeof(startup)};
    PROCESS_INFORMATION process{};
    if (LaunchEngineProcess(command, engine, CREATE_NO_WINDOW | BELOW_NORMAL_PRIORITY_CLASS, startup, process)) {
        CloseHandle(process.hThread);
        if (syncProcess_)
            CloseHandle(syncProcess_);
        syncProcess_ = process.hProcess;
    } else {
        Log("start engine sync", HRESULT_FROM_WIN32(GetLastError()));
    }
}

void HomeWindow::StartPhoneSync()
{
    if (phoneProcess_)
        return;
    std::wstring engine = ReadFirstLine(dir_ + L"\\engine_path.txt");
    view_.phone_sync = {PhoneSyncState::Failed};
    SECURITY_ATTRIBUTES inherit{sizeof inherit, nullptr, TRUE};
    HANDLE childInput = nullptr, childOutput = nullptr;
    if (engine.empty() || !CreatePipe(&childInput, &phoneInput_, &inherit, 0))
        return;
    CreatePipe(&phoneOutput_, &childOutput, &inherit, 0);
    SetHandleInformation(phoneInput_, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(phoneOutput_, HANDLE_FLAG_INHERIT, 0);
    std::wstring command = PythonCommand(L"phone_sync.py");
    STARTUPINFOW startup{sizeof(startup)};
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = childInput;
    startup.hStdOutput = childOutput;
    PROCESS_INFORMATION process{};
    if (LaunchEngineProcess(command, engine, CREATE_NO_WINDOW, startup, process, TRUE)) {
        CloseHandle(process.hThread);
        phoneProcess_ = process.hProcess;
        phoneText_.clear();
        view_.phone_sync = {PhoneSyncState::Starting};
    } else {
        Log("start phone sync", HRESULT_FROM_WIN32(GetLastError()));
        CloseHandle(phoneInput_);
        CloseHandle(phoneOutput_);
        phoneInput_ = phoneOutput_ = nullptr;
    }
    CloseHandle(childInput);
    CloseHandle(childOutput);
}

void HomeWindow::StopPhoneSync()
{
    if (!phoneProcess_)
        return;
    CloseHandle(phoneInput_);  // tells the server to stop
    CloseHandle(phoneOutput_);
    CloseHandle(phoneProcess_);
    phoneProcess_ = phoneInput_ = phoneOutput_ = nullptr;
}

// The server prints "ready<TAB>code" when a phone can connect, and "done" when one has finished
void HomeWindow::CheckPhoneSync()
{
    if (!phoneProcess_ || QuestionOpen())
        return;
    bool ended = WaitForSingleObject(phoneProcess_, 0) == WAIT_OBJECT_0;
    DWORD waiting = 0;
    while (PeekNamedPipe(phoneOutput_, nullptr, 0, nullptr, &waiting, nullptr) && waiting) {
        char buffer[4096];
        DWORD got = 0;
        if (!ReadFile(phoneOutput_, buffer, std::min<DWORD>(waiting, sizeof buffer), &got, nullptr) || !got)
            break;
        phoneText_.append(buffer, got);
    }
    MergePhoneSync();
    PhoneSyncState& state = view_.phone_sync;
    PhoneSyncState::Step before = state.step;
    size_t end = phoneText_.find('\n');
    if (state.step == PhoneSyncState::Starting && end != std::string::npos) {
        std::vector<std::wstring> parts = Split(FromUtf8(phoneText_.substr(0, end)), L'\t');
        if (parts.size() == 2 && parts[0] == L"ready" && parts[1].size() >= 10)
            state = {PhoneSyncState::Ready, parts[1].substr(0, 10)};
    }
    if (ended) {
        bool done = phoneText_.find("\ndone") != std::string::npos;
        state = {done ? PhoneSyncState::Done : state.step == PhoneSyncState::Ready ? PhoneSyncState::Stopped : PhoneSyncState::Failed};
        StopPhoneSync();
        StartEngineSync();  // the plays and songs that came from the phone
    }
    if (state.step != before)
        Repaint();
}

void HomeWindow::StartStats()
{
    if (statsProcess_)
        return;
    view_.stats.step = ListeningStats::Failed;
    std::wstring engine = ReadFirstLine(dir_ + L"\\engine_path.txt");
    if (engine.empty())
        return;

    SECURITY_ATTRIBUTES inherit{sizeof inherit, nullptr, TRUE};
    HANDLE output = nullptr, childOutput = nullptr;
    if (!CreatePipe(&output, &childOutput, &inherit, 0))
        return;
    HANDLE input = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &inherit,
                               OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (input != INVALID_HANDLE_VALUE && SetHandleInformation(output, HANDLE_FLAG_INHERIT, 0)) {
        const wchar_t* periods[] = {L"week", L"month", L"year", L"all"};
        statsPeriod_ = view_.stats_period();
        std::wstring command = PythonCommand(std::wstring(L"-B stats.py --period ") + periods[statsPeriod_] + L" --tsv");
        STARTUPINFOW startup{sizeof(startup)};
        startup.dwFlags = STARTF_USESTDHANDLES;
        startup.hStdInput = input;
        startup.hStdOutput = startup.hStdError = childOutput;
        PROCESS_INFORMATION process{};
        if (LaunchEngineProcess(command, engine, CREATE_NO_WINDOW, startup, process, TRUE)) {
            CloseHandle(process.hThread);
            statsProcess_ = process.hProcess;
            statsOutput_ = output;
            view_.stats.step = ListeningStats::Loading;
        } else {
            Log("start listening stats", HRESULT_FROM_WIN32(GetLastError()));
        }
    }
    if (input != INVALID_HANDLE_VALUE)
        CloseHandle(input);
    CloseHandle(childOutput);
    if (!statsProcess_)
        CloseHandle(output);
}

void HomeWindow::StopStats()
{
    if (statsProcess_) {
        CloseHandle(statsOutput_);
        CloseHandle(statsProcess_);
        statsOutput_ = statsProcess_ = nullptr;
    }
    statsText_.clear();
}

// Runs one scrobble.py call in the background; its one line of JSON is read when it ends (CheckScrobble). The token goes in through stdin.
void HomeWindow::StartScrobble(const std::wstring& args, const std::string& input, ScrobbleJob job)
{
    StopScrobble();
    std::wstring engine = ReadFirstLine(dir_ + L"\\engine_path.txt");
    std::wstring folder = dir_;
    while (!folder.empty() && folder.back() == L'\\')
        folder.pop_back();
    SECURITY_ATTRIBUTES inherit{sizeof inherit, nullptr, TRUE};
    HANDLE childInput = nullptr, parentInput = nullptr, parentOutput = nullptr, childOutput = nullptr;
    HANDLE errors = CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &inherit, OPEN_EXISTING,
                                FILE_ATTRIBUTE_NORMAL, nullptr);
    bool started = false;
    if (!engine.empty() && !folder.empty() && errors != INVALID_HANDLE_VALUE && CreatePipe(&childInput, &parentInput, &inherit, 0) &&
        CreatePipe(&parentOutput, &childOutput, &inherit, 0)) {
        SetHandleInformation(parentInput, HANDLE_FLAG_INHERIT, 0);
        SetHandleInformation(parentOutput, HANDLE_FLAG_INHERIT, 0);
        std::wstring command = PythonCommand(L"-B scrobble.py " + args + L" --data-dir \"" + folder + L"\"");
        STARTUPINFOW startup{sizeof(startup)};
        startup.dwFlags = STARTF_USESTDHANDLES;
        startup.hStdInput = childInput;
        startup.hStdOutput = childOutput;
        startup.hStdError = errors;
        PROCESS_INFORMATION process{};
        if (LaunchEngineProcess(command, engine, CREATE_NO_WINDOW, startup, process, TRUE)) {
            CloseHandle(process.hThread);
            scrobbleProcess_ = process.hProcess;
            scrobbleOutput_ = parentOutput;
            parentOutput = nullptr;
            scrobbleJob_ = job;
            started = true;
            DWORD written = 0;
            if (!input.empty())
                WriteFile(parentInput, input.data(), (DWORD)input.size(), &written, nullptr);
        } else {
            Log("start scrobble", HRESULT_FROM_WIN32(GetLastError()));
        }
    }
    for (HANDLE h : {childInput, parentInput, parentOutput, childOutput})
        if (h)
            CloseHandle(h);
    if (errors != INVALID_HANDLE_VALUE)
        CloseHandle(errors);
    if (!started && job != ScrobbleJob::Status) {
        view_.scrobble.step = ScrobbleState::Idle;
        view_.scrobble.error = L"Couldn't start the scrobbling helper.";
        Repaint();
    }
}

void HomeWindow::StopScrobble()
{
    if (scrobbleProcess_) {
        if (WaitForSingleObject(scrobbleProcess_, 0) == WAIT_TIMEOUT)
            TerminateProcess(scrobbleProcess_, 1);
        CloseHandle(scrobbleProcess_);
        CloseHandle(scrobbleOutput_);
    }
    scrobbleProcess_ = scrobbleOutput_ = nullptr;
    scrobbleJob_ = ScrobbleJob::None;
    scrobbleText_.clear();
}

void HomeWindow::CheckScrobble()
{
    if (!scrobbleProcess_)
        return;
    const bool finished = WaitForSingleObject(scrobbleProcess_, 0) == WAIT_OBJECT_0;
    DWORD waiting = 0;
    while (scrobbleText_.size() < 65536 && PeekNamedPipe(scrobbleOutput_, nullptr, 0, nullptr, &waiting, nullptr) && waiting) {
        char buffer[4096];
        DWORD got = 0;
        if (!ReadFile(scrobbleOutput_, buffer, std::min<DWORD>(waiting, sizeof buffer), &got, nullptr) || !got)
            break;
        scrobbleText_.append(buffer, got);
    }
    if (!finished && scrobbleText_.size() < 65536)
        return;
    const ScrobbleJob job = scrobbleJob_;
    const std::string text = scrobbleText_;
    StopScrobble();
    ScrobbleState& state = view_.scrobble;
    bool ok = false;
    JsonBoolField(text, "ok", ok);
    std::wstring error = JsonStringField(text, "error");
    if (job == ScrobbleJob::Login) {
        if (ok) {
            view_.ScrobbleLoggedIn(JsonStringField(text, "user_name"));
        } else {
            state.step = ScrobbleState::Idle;
            state.error = error.empty() ? L"Couldn't reach ListenBrainz." : error;
        }
    } else if (job == ScrobbleJob::Status) {
        ParseScrobbleStatus(text, state);
    }
    Repaint();
}

// The Settings page's scrobbling buttons: each starts one scrobble.py call
void HomeWindow::PerformScrobble(const Action& action)
{
    if (dir_.empty())
        return;
    if (action.type == Action::ScrobbleConnect) {
        StartScrobble(L"--listenbrainz-login --stdin", Utf8(action.path) + "\n", ScrobbleJob::Login);  // the token goes in through stdin
    } else if (action.type == Action::ScrobbleSetOn) {
        StartScrobble(action.track ? L"--set-enabled on" : L"--set-enabled off", {}, ScrobbleJob::Status);
    } else if (action.type == Action::ScrobbleDisconnect) {
        StartScrobble(L"--disconnect", {}, ScrobbleJob::Status);
    }
    Repaint();
}

// A play that has ended goes to scrobble.py, which checks the scrobbling rules (long enough, not skipped) and sends or queues it.
void HomeWindow::ScrobbleListen(const std::wstring& path, double playedSeconds, long long startedAt)
{
    if (dir_.empty() || !view_.scrobble.connected || !view_.scrobble.on || playedSeconds < 30.0 || path.empty() ||
        path.find(L'"') != std::wstring::npos)
        return;
    std::wstring engine = ReadFirstLine(dir_ + L"\\engine_path.txt");
    std::wstring folder = dir_;
    while (!folder.empty() && folder.back() == L'\\')
        folder.pop_back();
    if (engine.empty() || folder.empty())
        return;
    std::wstring command = PythonCommand(L"-B scrobble.py --listen \"" + path + L"\" --played " +
                                         std::to_wstring((long long)playedSeconds) + L" --at " +
                                         std::to_wstring(startedAt) + L" --data-dir \"" + folder + L"\"");
    STARTUPINFOW startup{sizeof(startup)};
    PROCESS_INFORMATION process{};
    if (LaunchEngineProcess(command, engine, CREATE_NO_WINDOW | DETACHED_PROCESS | BELOW_NORMAL_PRIORITY_CLASS, startup, process)) {
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
    } else {
        Log("start scrobble listen", HRESULT_FROM_WIN32(GetLastError()));
    }
}

void HomeWindow::CheckStats()
{
    if (!statsProcess_)
        return;
    const bool finished = WaitForSingleObject(statsProcess_, 0) == WAIT_OBJECT_0;
    DWORD waiting = 0;
    while (PeekNamedPipe(statsOutput_, nullptr, 0, nullptr, &waiting, nullptr) && waiting) {
        char buffer[4096];
        DWORD got = 0;
        if (!ReadFile(statsOutput_, buffer, std::min<DWORD>(waiting, sizeof buffer), &got, nullptr) || !got)
            break;
        statsText_.append(buffer, got);
        if (statsText_.size() > 1024 * 1024)
            break;
    }
    const bool oversized = statsText_.size() > 1024 * 1024;
    if (!finished && !oversized)
        return;
    if (statsPeriod_ == view_.stats_period()) {
        DWORD exitCode = 1;
        if (oversized || !GetExitCodeProcess(statsProcess_, &exitCode) || exitCode != 0 ||
            !ParseListeningStats(statsText_, view_.stats))
            view_.stats.step = ListeningStats::Failed;
        StopStats();
    } else {
        StopStats();
        StartStats();
    }
    Repaint();
}

// Adds the likes and playlist songs the phone sent (sync_merge.tsv). Only this window writes likes and playlists, so the
// server leaves them here, and takes them for done once their id is in sync_merge.applied.
void HomeWindow::MergePhoneSync()
{
    if (dir_.empty() || !playlistsRead_ || !likesRead_ || QuestionOpen())
        return;
    Library merge;
    if (!LoadHomeFile(dir_ + L"\\sync_merge.tsv", merge) || merge.lists.empty() || merge.lists[0].kind != L"id" ||
        merge.lists[0].name == ReadFirstLine(dir_ + L"\\sync_merge.applied"))
        return;
    std::vector<std::wstring> likes = view_.likes();
    for (const PlaylistItem& from : merge.lists) {
        if (from.kind == L"likes") {
            for (const TrackItem& track : from.tracks)
                if (std::none_of(likes.begin(), likes.end(), [&](const std::wstring& p) { return EqualsPathIgnoreCase(p, track.path); }))
                    likes.push_back(track.path);
        } else if (from.kind == L"user") {
            auto& lists = view_.library.lists;
            auto same = std::find_if(lists.begin(), lists.end(),
                                     [&](const PlaylistItem& p) { return p.kind == L"user" && p.name == from.name; });
            int index = (int)(same - lists.begin());
            if (same == lists.end()) {
                lists.push_back({from.name, L"user", {}});
                view_.LibraryChanged();
            }
            view_.AddTracksToPlaylist(index, from.tracks);
        }
    }
    if (!SaveLikesFile(dir_ + L"\\likes.txt", likes) || !SavePlaylists()) {
        Log("save phone sync", HRESULT_FROM_WIN32(GetLastError()));
        return;
    }
    std::ofstream(dir_ + L"\\sync_merge.applied", std::ios::binary) << Utf8(merge.lists[0].name) << "\n";
    Reload();
    Repaint();
}

void HomeWindow::StartDjPrewarm()
{
    std::wstring engine = ReadFirstLine(dir_ + L"\\engine_path.txt");
    if (VoiceServerCommand(engine, [](const std::wstring& path) {
            return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
        }).empty())
        return;
    std::wstring command = PythonCommand(L"dj.py --prewarm");
    STARTUPINFOW startup{sizeof(startup)};
    PROCESS_INFORMATION process{};
    if (LaunchEngineProcess(command, engine, CREATE_NO_WINDOW | DETACHED_PROCESS | BELOW_NORMAL_PRIORITY_CLASS, startup, process)) {
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
    } else {
        Log("start dj prewarm", HRESULT_FROM_WIN32(GetLastError()));
    }
}

bool HomeWindow::VoiceAvailable()
{
    std::wstring engine = ReadFirstLine(dir_ + L"\\engine_path.txt");
    return !VoiceServerCommand(engine, [](const std::wstring& path) {
        return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
    }).empty();
}

// Loads the DJ's models only when the DJ is first used, so opening Midnight leaves the graphics card alone.
bool HomeWindow::WarmUpDj()
{
    if (!voiceExpected_ || warmStarted_)
        return false;
    warmStarted_ = true;
    openTick_ = GetTickCount64();
    readyCheckTick_ = 0;
    DeleteFileW((dir_ + L"\\dj_ready").c_str());
    dj_.ready = false;
    dj_.warming = true;
    StartVoiceServer();
    StartDjPrewarm();
    return true;
}

// Frees the graphics card when the DJ is turned off or Midnight closes: the voice server quits and the line model unloads.
void HomeWindow::ReleaseDjModels()
{
    if (!voiceExpected_ || !warmStarted_)
        return;
    warmStarted_ = false;
    std::wstring engine = ReadFirstLine(dir_ + L"\\engine_path.txt");
    if (engine.empty())
        return;
    std::wstring command = PythonCommand(L"dj.py --release");
    STARTUPINFOW startup{sizeof(startup)};
    PROCESS_INFORMATION process{};
    if (LaunchEngineProcess(command, engine, CREATE_NO_WINDOW | DETACHED_PROCESS | BELOW_NORMAL_PRIORITY_CLASS, startup, process)) {
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
    } else {
        Log("release dj models", HRESULT_FROM_WIN32(GetLastError()));
    }
}

void HomeWindow::StartVoiceServer()
{
    std::wstring engine = ReadFirstLine(dir_ + L"\\engine_path.txt");
    std::wstring command = VoiceServerCommand(engine, [](const std::wstring& path) {
        return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
    });
    if (command.empty())
        return;
    STARTUPINFOW startup{sizeof(startup)};
    PROCESS_INFORMATION process{};
    if (LaunchEngineProcess(command, engine, CREATE_NO_WINDOW | DETACHED_PROCESS | BELOW_NORMAL_PRIORITY_CLASS, startup, process)) {
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
    } else {
        Log("start voice server", HRESULT_FROM_WIN32(GetLastError()));
    }
}

void HomeWindow::Reload()
{
    Library library;
    LoadHomeFile(dir_ + L"\\home.tsv", library);
    Library userLists;
    // A file that is there but can't be read keeps what is in memory, and is not written over until it has been read
    bool readable = LoadHomeFile(dir_ + L"\\user_playlists.tsv", userLists);
    if (readable || !FileExists(dir_ + L"\\user_playlists.tsv")) {
        playlistsRead_ = true;
    } else {
        for (const PlaylistItem& p : view_.library.lists)
            if (p.kind == L"user")
                userLists.lists.push_back(p);
    }
    if (!userLists.lists.empty()) {
        auto it = std::find_if(library.lists.begin(), library.lists.end(),
                               [](const PlaylistItem& p) { return p.kind == L"browse"; });
        // A song added to a playlist was saved with what was known then (often just its file name): take the tags
        // and cover the engine has read from the file since
        std::unordered_map<std::wstring, const TrackItem*> known;
        for (const auto& list : library.lists)
            for (const auto& t : list.tracks)
                if (!t.path.empty())
                    known.emplace(MusicPathKey(t.path), &t);
        for (auto& p : userLists.lists)
            for (auto& t : p.tracks) {
                if (t.path.empty())
                    continue;
                auto found = known.find(MusicPathKey(t.path));
                if (found != known.end()) {
                    t = *found->second;
                } else if (host_ && t.artist.empty() && t.album.empty() && t.title == TrackFromPath(t.path).title) {
                    importedTagPaths_.insert(t.path);
                }
            }
        for (auto& p : userLists.lists) {
            p.kind = L"user";
            it = library.lists.insert(it, std::move(p)) + 1;
        }
    }
    const bool dj = dir_.empty() || GetFileAttributesW((dir_ + L"\\no_dj").c_str()) == INVALID_FILE_ATTRIBUTES;
    if (!dj)
        library.lists.erase(std::remove_if(library.lists.begin(), library.lists.end(),
                                           [](const PlaylistItem& p) { return p.kind == L"dj"; }),
                            library.lists.end());
    view_.SetArtistMerges(LoadArtistMerges(dir_ + L"\\artist_merge.tsv"));
    view_.SetLibrary(std::move(library));
    RefreshImportedTags();
    if (player_) {
        std::set<std::wstring> paths;  // a song is in several lists
        for (const PlaylistItem& list : view_.library.lists)
            for (const TrackItem& track : list.tracks)
                paths.insert(track.path);
        player_->SetLibraryPaths({paths.begin(), paths.end()});
    }
    std::vector<std::wstring> likes;
    if (LoadLikesFile(dir_ + L"\\likes.txt", likes) || !FileExists(dir_ + L"\\likes.txt")) {
        likesRead_ = true;
        view_.SetLikes(std::move(likes));
    }
    Theme theme;
    ApplyThemeJson(ReadFileBytes(dir_ + L"\\theme.json"), theme);
    view_.theme = theme;
    std::wstring profilePath = dir_.empty() ? std::wstring() : (dir_ + L"\\profile.png");
    view_.SetProfileImage(FileExists(profilePath) ? profilePath : std::wstring());
    if (!dir_.empty()) {
        view_.SetLyricsDir(dir_);
        std::vector<std::pair<std::wstring, double>> lyricOffsets;
        if (LoadLyricsOffsetsFile(dir_ + L"\\lyrics_offsets.tsv", lyricOffsets))
            view_.SetLyricsOffsets(std::move(lyricOffsets));
        std::vector<TrackItem> added;
        if (LoadAddedSongsFile(dir_ + L"\\added_songs.tsv", added) && !added.empty()) {
            int libIdx = view_.EnsureLibraryList();
            view_.AddTracksToPlaylist(libIdx, added);
        }
        View::animations_enabled = GetFileAttributesW((dir_ + L"\\no_animations").c_str()) == INVALID_FILE_ATTRIBUTES;
        SettingsState st = view_.settings();
        st.dj = dj;
        st.animations = View::animations_enabled;
        st.discord = GetFileAttributesW((dir_ + L"\\no_discord").c_str()) == INVALID_FILE_ATTRIBUTES;
        st.online = GetFileAttributesW((dir_ + L"\\no_online").c_str()) == INVALID_FILE_ATTRIBUTES;
        st.visualizer = GetFileAttributesW((dir_ + L"\\no_visualizer").c_str()) == INVALID_FILE_ATTRIBUTES;
        LoadMusicDirsFile(dir_ + L"\\music_dirs.txt", st.musicDirs);
        view_.SetSettings(st);
        if (!scrobbleProcess_)
            StartScrobble(L"--status", {}, ScrobbleJob::Status);  // is scrobbling set up? (no network)
    }
}

bool HomeWindow::SavePlaylists()
{
    if (dir_.empty())
        return true;
    bool saved = playlistsRead_ && SaveUserPlaylistsFile(dir_ + L"\\user_playlists.tsv", view_.library);
    if (!saved)
        Log("SaveUserPlaylistsFile", HRESULT_FROM_WIN32(GetLastError()));
    return saved;
}

void HomeWindow::FocusForm()
{
    if (miniPlayer_) {
        ShowWindow(miniPlayer_, SW_SHOW);
        SetForegroundWindow(miniPlayer_);
        return;
    }
    if (!window_)
        return;
    window_->Show();
    if (HWND hwnd = window_->Handle()) {
        if (IsWindow(hwnd)) {
            if (IsIconic(hwnd))
                ShowWindow(hwnd, SW_RESTORE);
            else if (!IsWindowVisible(hwnd))
                ShowWindow(hwnd, SW_SHOW);
            SetWindowPos(hwnd, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
            BringWindowToTop(hwnd);
            SetForegroundWindow(hwnd);
        }
    }
    window_->Focus();
}

void HomeWindow::OpenMiniPlayer()
{
    HWND main = window_ ? window_->Handle() : nullptr;
    if (miniPlayer_ || !main)
        return;
    MONITORINFO monitor{sizeof monitor};
    if (!GetMonitorInfoW(MonitorFromWindow(main, MONITOR_DEFAULTTONEAREST), &monitor))
        return;

    HINSTANCE instance = GetModuleHandleW(nullptr);
    WNDCLASSW wc{};
    wc.lpfnWndProc = MiniPlayerWndProc;
    wc.hInstance = instance;
    wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
    wc.lpszClassName = kMiniPlayerClass;
    if (!RegisterClassW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        Log("register mini-player", HRESULT_FROM_WIN32(GetLastError()));
        return;
    }

    miniPlayer_ = CreateWindowExW(WS_EX_TOPMOST | WS_EX_APPWINDOW, kMiniPlayerClass, L"Midnight Mini-Player", WS_POPUP,
                                  monitor.rcWork.right - View::kMiniPlayerWidth - 16,
                                  monitor.rcWork.bottom - View::kMiniPlayerHeight - 16,
                                  View::kMiniPlayerWidth, View::kMiniPlayerHeight, nullptr, nullptr, instance, this);
    if (!miniPlayer_) {
        Log("create mini-player", HRESULT_FROM_WIN32(GetLastError()));
        UnregisterClassW(kMiniPlayerClass, instance);
        return;
    }
    view_.SetMiniPlayerOpen(true);
    window_->Hide();
    ShowWindow(miniPlayer_, SW_SHOW);
}

void HomeWindow::CloseMiniPlayer(bool restore)
{
    if (!miniPlayer_)
        return;
    DestroyWindow(miniPlayer_);
    UnregisterClassW(kMiniPlayerClass, GetModuleHandleW(nullptr));
    if (restore) {
        if (window_ && window_->Handle())
            ShowWindow(window_->Handle(), SW_SHOW);
        FocusForm();
        Repaint();
    }
}

LRESULT CALLBACK HomeWindow::MiniPlayerWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if (msg == WM_NCCREATE) {
        auto* create = reinterpret_cast<const CREATESTRUCTW*>(lParam);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(create->lpCreateParams));
    }
    auto* self = reinterpret_cast<HomeWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (!self)
        return DefWindowProcW(hwnd, msg, wParam, lParam);

    switch (msg) {
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        HDC dc = BeginPaint(hwnd, &paint);
        POINT mouse{};
        GetCursorPos(&mouse);
        ScreenToClient(hwnd, &mouse);
        RECT client{};
        GetClientRect(hwnd, &client);
        self->view_.PaintMiniPlayer(dc, client.right, client.bottom, mouse);
        EndPaint(hwnd, &paint);
        return 0;
    }
    case WM_NCHITTEST: {
        POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        ScreenToClient(hwnd, &point);
        if (point.y < 54 && self->view_.MiniPlayerHit(point).type == Action::None)
            return HTCAPTION;
        return HTCLIENT;
    }
    case WM_SETCURSOR:
        if (LOWORD(lParam) == HTCLIENT) {
            POINT point{};
            GetCursorPos(&point);
            ScreenToClient(hwnd, &point);
            if (self->view_.MiniPlayerHit(point).type != Action::None) {
                SetCursor(LoadCursorW(nullptr, MAKEINTRESOURCEW(32649)));
                return TRUE;
            }
        }
        break;
    case WM_MOUSEMOVE: {
        TRACKMOUSEEVENT track{sizeof track, TME_LEAVE, hwnd, 0};
        TrackMouseEvent(&track);
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }
    case WM_MOUSELEAVE:
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    case WM_LBUTTONDOWN:
        self->Perform(self->view_.MiniPlayerHit({GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)}));
        return 0;
    case WM_KEYDOWN:
        if (wParam == VK_ESCAPE) {
            self->CloseMiniPlayer(true);
            return 0;
        }
        if (wParam == VK_SPACE) {
            self->Perform({Action::TogglePlay});
            return 0;
        }
        break;
    case WM_SYSKEYDOWN:
        if (wParam == VK_F4 && (lParam & (1L << 29))) {
            self->CloseMiniPlayer(true);
            return 0;
        }
        break;
    case WM_CLOSE:
        self->CloseMiniPlayer(true);
        return 0;
    case WM_NCDESTROY:
        self->miniPlayer_ = nullptr;
        self->view_.SetMiniPlayerOpen(false);
        break;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

void HomeWindow::Open()
{
    if (!host_)
        return;
    if (open_) {
        FocusForm();
        return;
    }
    // Two Midnights would save over each other's likes and playlists
    std::wstring name = L"Local\\Midnight " + dir_;
    std::replace(name.begin() + 6, name.end(), L'\\', L'/');
    openMutex_ = CreateMutexW(nullptr, FALSE, name.c_str());
    if (openMutex_ && GetLastError() == ERROR_ALREADY_EXISTS) {
        CloseOpenMutex();
        MessageBoxW(nullptr, L"Midnight is already open. Close that one first.", L"Midnight", MB_ICONINFORMATION);
        return;
    }
    open_ = true;
    StartEngineSync();
    voiceExpected_ = VoiceAvailable();
    warmStarted_ = false;
    pendingActivate_ = false;
    Reload();
    MergePhoneSync();

    window_ = host_->AttachWindow(this);
    if (!window_) {
        CloseOpenMutex();
        open_ = false;
        return;
    }

    RECT work{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    int width = std::min<int>(kFormWidth, work.right - work.left), height = std::min<int>(kFormHeight, work.bottom - work.top);
    int left = (work.left + work.right - width) / 2, top = (work.top + work.bottom - height) / 2;
    window_->SetBounds(RECT{left, top, left + width, top + height});

    dj_ = {};
    animFast_ = false;
    lyricsLive_ = false;
    dj_.ready = true;  // cold but clickable: the first click warms the DJ up
    view_.SetNowViewOpen(GetFileAttributesW((dir_ + L"\\now_view").c_str()) != INVALID_FILE_ATTRIBUTES);
    setMode_ = false;
    djSetTracks_.clear();
    if (!dir_.empty()) {
        SetFlagFile(dir_ + L"\\dj_set", false);
        WriteDjOff(true);
    }
    view_.SetDj(dj_);
    ULONGLONG now = GetTickCount64();
    djStartTick_ = now;
    djLastTick_ = now;
    djLastPollTick_ = now - 500;
    outputPollTick_ = now;
    SyncPlayer();
    SyncOutputs();
    SyncQueue();
    StartDjTimer();
    InstallFormDropTarget();
    window_->Show();
    if (!window_->Handle() || !IsWindowVisible(window_->Handle())) {
        Teardown();
        return;
    }
    FocusForm();
}

void HomeWindow::CloseOpenMutex()
{
    if (openMutex_)
        CloseHandle(openMutex_);
    openMutex_ = nullptr;
}

void HomeWindow::Teardown()
{
    pendingAlbumPlay_ = {};
    CloseMiniPlayer(false);
    CloseOpenMutex();
    UninstallFormDropTarget();
    StopPhoneSync();
    StopStats();
    StopScrobble();
    StopDjTimer();
    CloseVisuals();
    CancelIntro(true);
    CloseDjProcess(false);
    CancelBreak(true);
    RestoreVolume();
    RestoreShuffle();
    SetDjSetMode(false);
    djPlaylistId_.clear();
    WriteDjOff(true);
    sleepEndOfTrack_ = false;
    sleepPauseAfterFade_ = false;
    smartShuffle_ = false;
    smartBasePaths_.clear();
    smartAddedPaths_.clear();
    smartPlaylist_ = nullptr;
    view_.ClearSleepTimer();
    if (window_ && host_)
        host_->DetachWindow();
    window_ = nullptr;
    open_ = false;
    animFast_ = false;
    lyricsLive_ = false;
    lyricsPollTick_ = 0;
    outputPollTick_ = 0;
    outputsLogged_ = false;
    loggedCurrentOutput_.clear();
    loggedOutputs_.clear();
    lastSeekTick_ = 0;
}

void HomeWindow::SyncOutputs()
{
    if (!open_ || !player_)
        return;
    std::wstring current = player_->OutputDevice();
    std::vector<std::wstring> list = player_->OutputDevices();

    if (!dir_.empty() && (!outputsLogged_ || current != loggedCurrentOutput_ || list != loggedOutputs_) &&
        (!current.empty() || !list.empty())) {
        outputsLogged_ = true;
        loggedCurrentOutput_ = current;
        loggedOutputs_ = list;
        auto file = OpenUiLog(dir_);
        file << "outputs current=\"" << Utf8(current) << "\" count=" << list.size();
        for (size_t i = 0; i < list.size(); ++i)
            file << " [" << i << "]=\"" << Utf8(list[i]) << "\"";
        file << "\n";
    }

    if (view_.SetOutputs(current, list))
        Repaint();
}

bool HomeWindow::IsSmartRecommendedPath(const std::wstring& path) const
{
    if (path.empty())
        return false;
    for (const std::wstring& rec : smartAddedPaths_) {
        if (EqualsPathIgnoreCase(rec, path))
            return true;
    }
    return false;
}

TrackItem HomeWindow::TrackFromPlaylistItem(const midnight::PlaylistItemPtr& item) const
{
    TrackItem out;
    if (!item)
        return out;
    out.path = PlaylistItemPath(item);
    if (!out.path.empty()) {
        int libIdx = view_.LibraryListIndex();
        if (libIdx >= 0) {
            for (const TrackItem& tr : view_.library.lists[libIdx].tracks) {
                if (EqualsPathIgnoreCase(tr.path, out.path))
                    return tr;
            }
        }
        for (const PlaylistItem& list : view_.library.lists) {
            for (const TrackItem& tr : list.tracks) {
                if (EqualsPathIgnoreCase(tr.path, out.path))
                    return tr;
            }
        }
        out = TrackFromPath(out.path);
    }
    TrackItem info = item->Info();
    if (!info.title.empty())
        out.title = info.title;
    if (!info.artist.empty())
        out.artist = info.artist;
    if (!info.album.empty())
        out.album = info.album;
    return out;
}

midnight::Playlist* HomeWindow::ActiveOrPlayingPlaylist(int* outPlayingIndex) const
{
    if (outPlayingIndex)
        *outPlayingIndex = -1;
    if (!player_)
        return nullptr;
    if (midnight::PlaylistItemPtr curItem = player_->CurrentItem()) {
        if (midnight::Playlist* pl = curItem->Owner()) {
            if (outPlayingIndex)
                *outPlayingIndex = curItem->Index();
            return pl;
        }
    }
    midnight::Playlist* pl = player_->PlayingPlaylist();
    if (!pl)
        pl = player_->ActivePlaylist();
    if (pl && outPlayingIndex)
        *outPlayingIndex = pl->PlayingIndex();
    return pl;
}

// The songs in the queue, for comparing only: the queue holds the references.
std::vector<midnight::PlaylistItemPtr> HomeWindow::QueuedItems() const
{
    std::vector<midnight::PlaylistItemPtr> items;
    if (!player_)
        return items;
    const midnight::PlaybackQueue& queue = player_->Queue();
    items.reserve(queue.Count());
    for (int i = 0; i < queue.Count(); ++i) {
        if (midnight::PlaylistItemPtr item = queue.Item(i))
            items.push_back(std::move(item));
    }
    return items;
}

// Where the songs under "Next from" are in the playlist: from `first` on, without the queued ones.
std::vector<int> HomeWindow::UnqueuedFrom(midnight::Playlist* playlist, int first) const
{
    std::vector<int> places;
    std::vector<midnight::PlaylistItemPtr> queued = QueuedItems();
    for (int i = first; i < playlist->Count(); ++i) {
        if (midnight::PlaylistItemPtr item = playlist->Item(i)) {
            if (std::find(queued.begin(), queued.end(), item) == queued.end())
                places.push_back(i);
        }
    }
    return places;
}

void HomeWindow::SyncQueue()
{
    if (!open_)
        return;
    std::vector<QueueItem> nextInQueue;
    std::vector<QueueItem> nextFromList;
    std::wstring listName;

    if (player_) {
        const midnight::PlaybackQueue& queue = player_->Queue();
        int count = queue.Count();
        for (int i = 0; i < count; ++i) {
            if (midnight::PlaylistItemPtr item = queue.Item(i)) {
                TrackItem tr = TrackFromPlaylistItem(item);
                if (!tr.path.empty() || !tr.title.empty()) {
                    bool rec = IsSmartRecommendedPath(tr.path);
                    nextInQueue.push_back({std::move(tr), rec});
                }
            }
        }
    }

    int playingIdx = -1;
    if (midnight::Playlist* pl = ActiveOrPlayingPlaylist(&playingIdx)) {
        listName = pl->Name();
        if (!listName.empty()) {
            for (int i = 0; i < (int)view_.library.lists.size(); ++i) {
                if (view_.library.lists[i].name == listName) {
                    view_.SetPlayingListIndex(i);
                    break;
                }
            }
        }
        for (int i : UnqueuedFrom(pl, playingIdx + 1)) {
            if (midnight::PlaylistItemPtr item = pl->Item(i)) {
                TrackItem tr = TrackFromPlaylistItem(item);
                bool rec = IsSmartRecommendedPath(tr.path);
                nextFromList.push_back({std::move(tr), rec});
            }
        }
    }

    view_.SetQueue(listName, std::move(nextInQueue), std::move(nextFromList));
}

void HomeWindow::ApplySmartShuffle(int listIndex, midnight::Playlist* wanted)
{
    smartShuffle_ = true;
    int target = listIndex;
    if (target < 0 || target >= (int)view_.library.lists.size())
        target = view_.LibraryListIndex();
    if (target >= 0 && target < (int)view_.library.lists.size())
        view_.RefreshSmartPicks(target);

    if (!player_)
        return;
    int curIdx = -1;
    midnight::Playlist* pl = ActiveOrPlayingPlaylist(&curIdx);
    if (wanted && pl != wanted) {  // a list about to be played: the player is still in the one before
        pl = wanted;
        curIdx = -1;
    }
    if (!pl)
        return;
    int total = pl->Count();
    if (total <= 0)
        return;
    smartPlaylist_ = pl;

    std::vector<midnight::PlaylistItemPtr> queued = QueuedItems();
    std::vector<std::wstring> allPaths;  // empty for a queued song, which stays where it is
    allPaths.reserve(total);
    bool firstTime = smartBasePaths_.empty();
    for (int i = 0; i < total; ++i) {
        if (midnight::PlaylistItemPtr item = pl->Item(i)) {
            std::wstring path = PlaylistItemPath(item);
            if (firstTime && !path.empty() && !IsSmartRecommendedPath(path) &&
                std::find(queuedCopies_.begin(), queuedCopies_.end(), item) == queuedCopies_.end())
                smartBasePaths_.push_back(path);
            allPaths.push_back(std::find(queued.begin(), queued.end(), item) == queued.end() ? path : std::wstring());
        }
    }

    int prefixEnd = (curIdx >= 0 && curIdx < total) ? curIdx + 1 : 0;
    std::vector<std::wstring> remainingBase;
    for (int i = prefixEnd; i < (int)allPaths.size(); ++i) {
        if (!allPaths[i].empty() && !IsSmartRecommendedPath(allPaths[i]))
            remainingBase.push_back(allPaths[i]);
    }
    std::mt19937 rng((unsigned)GetTickCount64());
    if (remainingBase.size() > 1)
        std::shuffle(remainingBase.begin(), remainingBase.end(), rng);

    const std::vector<TrackItem>& picks = view_.smart_picks();
    smartAddedPaths_.clear();
    std::vector<std::wstring> rebuilt;
    rebuilt.reserve(remainingBase.size() + picks.size());
    size_t pickIdx = 0;
    const size_t kEvery = 3;
    for (size_t i = 0; i < remainingBase.size(); ++i) {
        rebuilt.push_back(remainingBase[i]);
        if (pickIdx < picks.size() && ((i + 1) % kEvery == 0)) {
            rebuilt.push_back(picks[pickIdx].path);
            smartAddedPaths_.push_back(picks[pickIdx].path);
            ++pickIdx;
        }
    }
    if (remainingBase.size() < kEvery) {
        while (pickIdx < picks.size() && pickIdx < 3) {
            rebuilt.push_back(picks[pickIdx].path);
            smartAddedPaths_.push_back(picks[pickIdx].path);
            ++pickIdx;
        }
    }

    for (int i = (int)allPaths.size() - 1; i >= prefixEnd; --i) {
        if (!allPaths[i].empty())
            pl->RemoveAt(i);
    }

    pl->AddList(rebuilt, -1);
}

void HomeWindow::RestoreSmartShuffle()
{
    bool hadAdded = !smartAddedPaths_.empty() || !smartBasePaths_.empty();
    smartShuffle_ = false;
    if (!hadAdded || !player_) {
        smartAddedPaths_.clear();
        smartBasePaths_.clear();
        return;
    }
    int curIdx = -1;
    midnight::Playlist* pl = ActiveOrPlayingPlaylist(&curIdx);
    if (smartPlaylist_) {  // something else may be playing by now
        if (pl != smartPlaylist_)
            curIdx = -1;
        pl = smartPlaylist_;
        smartPlaylist_ = nullptr;
    }
    if (pl) {
        int total = pl->Count();
        int prefixEnd = (curIdx >= 0 && curIdx < total) ? curIdx + 1 : 0;
        if (!smartBasePaths_.empty()) {
            std::vector<int> rest = UnqueuedFrom(pl, prefixEnd);
            for (auto place = rest.rbegin(); place != rest.rend(); ++place)
                pl->RemoveAt(*place);
            std::vector<std::wstring> kept;  // the songs up to the playing one, and the queued ones that are in the list anyway
            for (int i = 0; i < pl->Count(); ++i) {
                if (midnight::PlaylistItemPtr item = pl->Item(i)) {
                    if (i < prefixEnd || std::find(queuedCopies_.begin(), queuedCopies_.end(), item) == queuedCopies_.end())
                        kept.push_back(PlaylistItemPath(item));
                }
            }
            auto isKept = [&](const std::wstring& p) {  // each kept song counts once: a list can hold a song twice
                auto same = std::find_if(kept.begin(), kept.end(), [&](const std::wstring& k) { return EqualsPathIgnoreCase(k, p); });
                if (same == kept.end())
                    return false;
                kept.erase(same);
                return true;
            };
            std::vector<std::wstring> restore;
            for (const std::wstring& bp : smartBasePaths_) {
                if (!isKept(bp))
                    restore.push_back(bp);
            }
            if (!restore.empty())
                pl->AddList(restore, -1);
        } else {
            for (int i = total - 1; i >= prefixEnd; --i) {
                if (midnight::PlaylistItemPtr item = pl->Item(i)) {
                    if (IsSmartRecommendedPath(PlaylistItemPath(item)))
                        pl->RemoveAt(i);
                }
            }
        }
    }
    smartAddedPaths_.clear();
    smartBasePaths_.clear();
}

void HomeWindow::StartSleepFadeOut()
{
    if (!player_)
        return;
    float cur = view_.now_playing().volume;
    if (duck_.active())
        duck_.End(&cur);
    else
        cur = player_->Volume();
    sleepSavedVol_ = std::max(0.0f, std::min(1.0f, cur));
    fadeFrom_ = sleepSavedVol_;
    fadeTo_ = 0.0f;
    fadeDuration_ = kSleepFadeSeconds;
    sleepPauseAfterFade_ = true;
    fadeStartTick_ = GetTickCount64();
    volumeFading_ = true;
    if (!djTimerId_)
        StartDjTimer();
}

void HomeWindow::SyncPlayer()
{
    if (!open_ || !player_)
        return;
    NowPlaying np;
    np.state = (int)player_->State();
    float vol = duck_.active() ? duck_.saved() : player_->Volume();
    np.volume = std::max(0.0f, std::min(1.0f, vol));

    bool shuffle = player_->Shuffle();
    if (dj_.enabled && shuffle && !restoringShuffle_ && !forcingShuffleOff_) {
        forcingShuffleOff_ = true;
        player_->SetShuffle(false);
        forcingShuffleOff_ = false;
        shuffle = false;
    }
    if (dj_.enabled) {
        np.shuffle = false;
        np.shuffleMode = ShuffleMode::Off;
    } else if (shuffle) {
        if (smartShuffle_ && !forcingShuffleOff_) {
            smartShuffle_ = false;
            smartAddedPaths_.clear();
            smartBasePaths_.clear();
        }
        np.shuffle = true;
        np.shuffleMode = ShuffleMode::On;
    } else if (smartShuffle_) {
        np.shuffle = true;
        np.shuffleMode = ShuffleMode::Smart;
    } else {
        np.shuffle = false;
        np.shuffleMode = ShuffleMode::Off;
    }

    np.repeat = player_->Repeat();

    std::wstring album;
    if (np.state != (int)midnight::PlayerState::Stopped) {
        TrackItem info;
        if (player_->CurrentTrackInfo(info)) {
            album = info.album;
            np.path = info.path;
            np.title = info.title;
            np.artist = info.artist;
            if (info.duration > 0)
                np.duration = info.duration;
        }
        double dur = player_->Duration();
        if (std::isfinite(dur) && dur > 0.0)
            np.duration = dur;
        double pos = player_->Position();
        if (std::isfinite(pos) && pos >= 0.0)
            np.position = pos;
        np.levelNote = player_->LevelNote();
    }

    SettingsState st = view_.settings();
    st.crossfade = player_->Crossfade();
    st.equalizer = player_->Equalizer();
    st.animations = View::animations_enabled;
    if (host_)
        host_->ReadSettings(st);

    bool trackChanged = !EqualsPathIgnoreCase(view_.now_playing().path, np.path);
    bool changed = view_.SetNowPlaying(np);
    changed = view_.SetSettings(st) || changed;
    if (trackChanged)
        lyricsPollTick_ = GetTickCount64();
    UpdatePresence(np, album);
    if (changed)
        Repaint();
}

bool HomeWindow::DiscordWanted() const
{
    // The plugin tests load this DLL too: they must never post their test songs to the user's real profile
    if (GetEnvironmentVariableW(L"MIDNIGHT_NO_DISCORD", nullptr, 0) > 0)
        return false;
    return dir_.empty() || GetFileAttributesW((dir_ + L"\\no_discord").c_str()) == INVALID_FILE_ATTRIBUTES;
}

// The cover link the engine found for a song (covers.tsv: "song path<TAB>image link"), or empty.
static std::string FindCoverUrl(const std::wstring& tsv, const std::wstring& path)
{
    std::string bytes = ReadFileBytes(tsv);
    size_t start = 0;
    while (start < bytes.size()) {
        size_t end = bytes.find('\n', start);
        if (end == std::string::npos)
            end = bytes.size();
        std::string line = bytes.substr(start, end - start);
        start = end + 1;
        size_t tab = line.find('\t');
        if (tab == std::string::npos)
            continue;
        std::string url = line.substr(tab + 1);
        while (!url.empty() && (url.back() == '\r' || url.back() == ' '))
            url.pop_back();
        std::wstring song(MultiByteToWideChar(CP_UTF8, 0, line.data(), (int)tab, nullptr, 0), L'\0');
        MultiByteToWideChar(CP_UTF8, 0, line.data(), (int)tab, &song[0], (int)song.size());
        if (EqualsPathIgnoreCase(song, path) && url.rfind("https://", 0) == 0)
            return url;
    }
    return {};
}

void HomeWindow::UpdatePresence(const NowPlaying& np, const std::wstring& album)
{
    if (!presence_)
        return;
    ULONGLONG now = GetTickCount64();
    if (!EqualsPathIgnoreCase(np.path, presenceCoverPath_)) {
        presenceCoverPath_ = np.path;
        presenceCover_.clear();
        presenceCoverTick_ = 0;
        presenceTrackTick_ = now;
    }
    // The engine looks the cover up when the song starts: check for it every 2 s during the song's first minute
    if (presenceCover_.empty() && !np.path.empty() && !dir_.empty() && now - presenceTrackTick_ < 60000 &&
        now - presenceCoverTick_ >= 2000) {
        presenceCoverTick_ = now;
        presenceCover_ = FindCoverUrl(dir_ + L"\\covers.tsv", np.path);
    }
    discord::Track track;
    track.path = np.path;
    track.title = np.title;
    track.artist = np.artist;
    track.album = album;
    track.position = np.position;
    track.duration = np.duration;
    track.clock = now / 1000.0;
    track.playing = np.state == (int)midnight::PlayerState::Playing;
    track.dj = dj_.enabled;
    track.coverUrl = presenceCover_;
    presence_->Update(track);
}

void HomeWindow::Repaint()
{
    if (miniPlayer_)
        InvalidateRect(miniPlayer_, nullptr, FALSE);
    else if (window_)
        window_->Invalidate();
}

void HomeWindow::OnPaint(HDC canvas, const RECT& r)
{
    int width = r.right - r.left, height = r.bottom - r.top;
    if (width <= 0 || height <= 0)
        return;
    // Note the scale the host draws at (display scaling) whenever it changes, to tell a mouse/picture mismatch apart
    XFORM xf{1, 0, 0, 1, 0, 0};
    int mode = GetGraphicsMode(canvas);
    if (mode == GM_ADVANCED)
        GetWorldTransform(canvas, &xf);
    int dpi = GetDeviceCaps(canvas, LOGPIXELSX);
    if (xf.eM11 != loggedScale_ || dpi != loggedDpi_) {
        loggedScale_ = xf.eM11;
        loggedDpi_ = dpi;
        clicksLogged_ = 0;
        auto file = OpenUiLog(dir_);
        file << "draw scale " << xf.eM11 << " x " << xf.eM22 << ", mode " << mode << ", dpi " << dpi << ", area " << width
             << " x " << height << " at " << r.left << "," << r.top << "\n";
    }
    POINT old{};
    SetViewportOrgEx(canvas, r.left, r.top, &old);
    view_.Paint(canvas, width, height);
    SetViewportOrgEx(canvas, old.x, old.y, nullptr);
    // A screen is easing in or out: step on a fast timer until it settles (the normal timer is far too slow for that)
    bool fast = view_.Animating();
    bool lyricsLive = view_.NeedsLyricsLiveTimer();
    if ((fast && !animFast_) || (lyricsLive && !lyricsLive_ && !animFast_)) {
        if (fast)
            animFast_ = true;
        if (lyricsLive)
            lyricsLive_ = true;
        StartDjTimer();
    }
}

void HomeWindow::Perform(const Action& action)
{
    if (action.type == Action::PlayList || action.type == Action::PlayTrack ||
        action.type == Action::QueuePlay || action.type == Action::ActivateDj ||
        action.type == Action::Previous || action.type == Action::Next || action.type == Action::TogglePlay)
        pendingAlbumPlay_ = {};
    if (action.type == Action::OpenMiniPlayer) {
        OpenMiniPlayer();
        return;
    }
    if (action.type == Action::RestoreMainWindow) {
        CloseMiniPlayer(true);
        return;
    }
    if (action.type == Action::SelectOutput) {
        if (player_ && !action.path.empty() && !player_->SetOutputDevice(action.path))
            Log("set output", E_FAIL);
        outputPollTick_ = GetTickCount64();
        SyncOutputs();
        Repaint();
        return;
    }
    if (action.type == Action::ToggleNowView) {
        SetFlagFile(dir_ + L"\\now_view", view_.now_view_open());
        if (view_.now_view_open())
            SyncQueue();
        Repaint();
        return;
    }
    if (action.type == Action::ToggleLyrics) {
        if (!dir_.empty())
            SetFlagFile(dir_ + L"\\now_view", view_.now_view_open());
        lyricsPollTick_ = GetTickCount64();
        Repaint();
        return;
    }
    if (action.type == Action::StartPhoneSync) {
        StartPhoneSync();
        Repaint();
        return;
    }
    if (action.type == Action::ScrobbleConnect || action.type == Action::ScrobbleSetOn || action.type == Action::ScrobbleDisconnect) {
        PerformScrobble(action);
        return;
    }
    if (action.type == Action::OpenLink) {
        if (action.path.rfind(L"https://listenbrainz.org/", 0) == 0)
            ShellExecuteW(window_ ? window_->Handle() : nullptr, L"open", action.path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        return;
    }
    if (action.type == Action::LoadStats) {
        StartStats();
        Repaint();
        return;
    }
    if (action.type == Action::SetLyricsOffset) {
        if (!dir_.empty() && !SaveLyricsOffsetsFile(dir_ + L"\\lyrics_offsets.tsv", view_.lyrics_offsets()))
            Log("SaveLyricsOffsetsFile", HRESULT_FROM_WIN32(GetLastError()));
        return;
    }
    if (action.type == Action::ChangeProfilePicture) {
        if (dir_.empty())
            return;
        HWND owner = window_ ? window_->Handle() : nullptr;
        auto picked = PickFileDialogPaths(owner, L"Choose profile picture", L"Image files", L"*.png;*.jpg;*.jpeg;*.bmp;*.gif",
                                          false, false);
        if (!picked.empty()) {
            std::wstring dst = dir_ + L"\\profile.png";
            view_.InvalidateArt(dst);
            if (SaveSquareProfilePng(picked[0], dst)) {
                view_.SetProfileImage(dst);
                Repaint();
            }
        }
        return;
    }
    if (action.type == Action::OpenSettings) {
        if (!dir_.empty()) {
            SettingsState st = view_.settings();
            LoadMusicDirsFile(dir_ + L"\\music_dirs.txt", st.musicDirs);
            view_.SetSettings(st);
        }
        SyncPlayer();
        Repaint();
        return;
    }
    if (action.type == Action::ToggleCrossfade || action.type == Action::ToggleEqualizer) {
        if (player_) {
            if (action.type == Action::ToggleCrossfade)
                player_->SetCrossfade(view_.settings().crossfade);
            else
                player_->SetEqualizer(view_.settings().equalizer);
        }
        SyncPlayer();
        return;
    }
    if (action.type == Action::ToggleVisualizer) {
        if (!dir_.empty())
            SetFlagFile(dir_ + L"\\no_visualizer", !view_.settings().visualizer);
        Repaint();
        return;
    }
    if (action.type == Action::ToggleDiscord) {
        bool on = view_.settings().discord;
        if (!dir_.empty())
            SetFlagFile(dir_ + L"\\no_discord", !on);
        if (on && !presence_ && DiscordWanted())
            presence_.reset(new discord::Presence());
        else if (!on)
            presence_.reset();  // clears the status
        Repaint();
        return;
    }
    if (action.type == Action::ToggleOnline) {
        if (!dir_.empty())
            SetFlagFile(dir_ + L"\\no_online", !view_.settings().online);
        Repaint();
        return;
    }
    if (action.type == Action::ToggleAnimations) {
        if (!dir_.empty())
            SetFlagFile(dir_ + L"\\no_animations", !View::animations_enabled);
        Repaint();
        return;
    }
    if (action.type == Action::RescanMusic) {
        StartEngineSync();  // the same scan as at start-up; the view reloads when it is done
        view_.scanning = syncProcess_ != nullptr;
        Repaint();
        return;
    }
    if (action.type == Action::AddMusicFolder) {
        if (dir_.empty())
            return;
        HWND owner = window_ ? window_->Handle() : nullptr;
        auto picked = PickFileDialogPaths(owner, L"Choose music folder", nullptr, nullptr, false, true);
        if (!picked.empty() && AppendMusicDir(picked[0])) {
            StartEngineSync();
            Repaint();
        }
        return;
    }
    if (action.type == Action::AddSongs) {
        HWND owner = window_ ? window_->Handle() : nullptr;
        auto picked = PickFileDialogPaths(
            owner, L"Add songs", L"Audio files",
            L"*.mp3;*.flac;*.m4a;*.wav;*.ogg;*.opus;*.aac;*.wma;*.alac;*.aiff;*.ape;*.wv", true, false);
        if (!picked.empty())
            ImportMediaPaths(picked, action.list);
        return;
    }
    if (action.type == Action::AddSongsFolder) {
        HWND owner = window_ ? window_->Handle() : nullptr;
        auto picked = PickFileDialogPaths(owner, L"Add folder", nullptr, nullptr, false, true);
        if (!picked.empty())
            ImportMediaPaths(picked, action.list);
        return;
    }
    if (action.type == Action::RemoveMusicFolder) {
        if (!dir_.empty()) {
            if (!SaveMusicDirsFile(dir_ + L"\\music_dirs.txt", view_.settings().musicDirs))
                Log("SaveMusicDirsFile", HRESULT_FROM_WIN32(GetLastError()));
            StartEngineSync();
        }
        Repaint();
        return;
    }
    if (action.type == Action::ChangeTheme) {
        if (!dir_.empty())
            AtomicWriteBytes(dir_ + L"\\theme.json", ThemeJson(view_.theme));
        Repaint();
        return;
    }
    if (action.type == Action::ChangeSound) {
        if (host_) {
            host_->ApplySettings(view_.settings());
            SyncPlayer();
        }
        Repaint();
        return;
    }
    if (action.type == Action::ActivateDj) {
        ActivateDj(action.list);
        return;
    }
    if (action.type == Action::ToggleDj) {
        if (dj_.enabled)
            DeactivateDj(true);
        else
            ActivateDj(-1);
        return;
    }
    if (action.type == Action::NewPlaylist || action.type == Action::AddTrack || action.type == Action::RemoveTrack ||
        action.type == Action::ReorderTrack || action.type == Action::RenamePlaylist ||
        action.type == Action::RemovePlaylistCover) {
        SavePlaylists();
        if (action.type == Action::ReorderTrack || action.type == Action::RenamePlaylist ||
            action.type == Action::RemovePlaylistCover || action.type == Action::RemoveTrack) {
            SyncQueue();
            Repaint();
        }
        return;
    }
    if (action.type == Action::DeletePlaylist) {
        if (action.list < 0 || action.list >= (int)view_.library.lists.size() ||
            view_.library.lists[action.list].kind != L"user")
            return;
        HWND owner = window_ ? window_->Handle() : nullptr;
        std::wstring ask = L"Delete \"" + view_.library.lists[action.list].name +
                           L"\"? It will be removed from Your Library. The songs stay on your computer.";
        if (MessageBoxW(owner, ask.c_str(), L"Delete playlist", MB_OKCANCEL | MB_ICONQUESTION | MB_DEFBUTTON2) != IDOK)
            return;
        view_.DeletePlaylist(action.list);
        SavePlaylists();
        SyncQueue();
        Repaint();
        return;
    }
    if (action.type == Action::ChoosePlaylistCover) {
        HWND owner = window_ ? window_->Handle() : nullptr;
        auto picked = PickFileDialogPaths(owner, L"Choose playlist cover", L"Image files", L"*.png;*.jpg;*.jpeg;*.bmp;*.gif",
                                          false, false);
        if (!picked.empty()) {
            view_.SetPlaylistCover(action.list, picked[0]);
            SavePlaylists();
            Repaint();
        }
        return;
    }
    if (action.type == Action::SetSleepTimer) {
        sleepEndOfTrack_ = false;
        if (sleepPauseAfterFade_) {
            sleepPauseAfterFade_ = false;
            volumeFading_ = false;
            if (player_)
                player_->SetVolume(sleepSavedVol_);
        }
        Repaint();
        return;
    }
    if (action.type == Action::SetSleepEndOfTrack) {
        sleepEndOfTrack_ = true;
        if (sleepPauseAfterFade_) {
            sleepPauseAfterFade_ = false;
            volumeFading_ = false;
            if (player_)
                player_->SetVolume(sleepSavedVol_);
        }
        Repaint();
        return;
    }
    if (action.type == Action::CancelSleepTimer) {
        sleepEndOfTrack_ = false;
        if (sleepPauseAfterFade_) {
            sleepPauseAfterFade_ = false;
            volumeFading_ = false;
            if (player_)
                player_->SetVolume(sleepSavedVol_);
        }
        SyncPlayer();
        Repaint();
        return;
    }
    if (action.type == Action::ToggleQueue) {
        SyncQueue();
        Repaint();
        return;
    }
    if (action.type == Action::QueuePlay) {
        manualTrackChange_ = true;
        if (action.list == 0 && player_) {
            midnight::PlaybackQueue& queue = player_->Queue();
            if (midnight::PlaylistItemPtr item = queue.Item(action.track)) {
                player_->PlayItem(item);  // while it is queued, so the list carries on from where it was
                queue.Remove(item);
            }
        } else if (action.list == 1 && player_) {
            int curIdx = -1;
            if (midnight::Playlist* pl = ActiveOrPlayingPlaylist(&curIdx)) {
                std::vector<int> places = UnqueuedFrom(pl, curIdx + 1);
                if (action.track >= 0 && action.track < (int)places.size()) {
                    if (midnight::PlaylistItemPtr item = pl->Item(places[action.track]))
                        player_->PlayItem(item);
                }
            }
        }
        manualTrackChange_ = false;
        SyncQueue();
        SyncPlayer();
        Repaint();
        return;
    }
    if (action.type == Action::QueueRemove) {
        if (action.list == 0 && player_) {
            if (midnight::PlaylistItemPtr item = player_->Queue().Item(action.track))
                Unqueue(item);
        } else if (action.list == 1) {
            int curIdx = -1;
            if (midnight::Playlist* pl = ActiveOrPlayingPlaylist(&curIdx)) {
                std::vector<int> places = UnqueuedFrom(pl, curIdx + 1);
                if (action.track >= 0 && action.track < (int)places.size())
                    pl->RemoveAt(places[action.track]);
            }
        }
        SyncQueue();
        Repaint();
        return;
    }
    if (action.type == Action::QueueClear) {
        if (player_) {
            midnight::PlaybackQueue& queue = player_->Queue();
            for (int i = queue.Count() - 1; i >= 0; --i) {
                if (midnight::PlaylistItemPtr item = queue.Item(i))
                    Unqueue(item);
            }
        }
        SyncQueue();
        Repaint();
        return;
    }
    if (action.type == Action::QueueReorder) {
        if (action.list == 0 && player_) {
            player_->Queue().MoveAt(action.track, action.sourceList);
        } else if (action.list == 1 && player_) {
            int curIdx = -1;
            if (midnight::Playlist* pl = ActiveOrPlayingPlaylist(&curIdx)) {
                std::vector<int> places = UnqueuedFrom(pl, curIdx + 1);
                int from = action.track, to = action.sourceList, count = (int)places.size();
                if (from >= 0 && to >= 0 && from < count && to < count && from != to) {
                    if (midnight::PlaylistItemPtr item = pl->Item(places[from])) {
                        std::wstring path = PlaylistItemPath(item);
                        // Without the moved song everything behind it is one place up, so this place is right both ways
                        pl->RemoveAt(places[from]);
                        pl->Add(path, places[to] < pl->Count() ? places[to] : -1);
                    }
                }
            }
        }
        SyncQueue();
        Repaint();
        return;
    }
    if (action.type == Action::LikeTrack || action.type == Action::UnlikeTrack) {
        if (!likesRead_ || !SaveLikesFile(dir_ + L"\\likes.txt", view_.likes()))
            Log("SaveLikesFile", HRESULT_FROM_WIN32(GetLastError()));
        int rating = action.type == Action::LikeTrack ? 5 : 0;
        if (!AppendLikeEventFile(dir_ + L"\\likes.jsonl", action.path, rating, (long long)time(nullptr)))
            Log("AppendLikeEventFile", HRESULT_FROM_WIN32(GetLastError()));
        return;
    }
    if (action.type == Action::Previous || action.type == Action::Next || action.type == Action::TogglePlay) {
        if (action.type == Action::Next && introMachine_.active()) {
            FinishIntroAndPlay();
            return;
        }
        if (action.type == Action::Next && dj_.enabled && setMode_) {
            TriggerDjNext();
            return;
        }
        if (action.type == Action::Next && breakMachine_.active())
            CancelBreak(true);
        if (action.type == Action::TogglePlay && sleepPauseAfterFade_) {
            sleepPauseAfterFade_ = false;
            volumeFading_ = false;
            if (player_)
                player_->SetVolume(sleepSavedVol_);
        }
        if (player_) {
            if (action.type == Action::Previous || action.type == Action::Next)
                manualTrackChange_ = true;
            if (action.type == Action::Previous)
                player_->Previous();
            else if (action.type == Action::Next)
                player_->Next();
            else
                player_->TogglePlay();
            manualTrackChange_ = false;
        }
        SyncPlayer();
        SyncQueue();
        return;
    }
    if (action.type == Action::ToggleShuffle) {
        if (dj_.enabled)
            return;
        ShuffleMode mode = view_.shuffle_mode();
        if (mode == ShuffleMode::On) {
            smartShuffle_ = false;
            smartAddedPaths_.clear();
            smartBasePaths_.clear();
            if (player_)
                player_->SetShuffle(true);
        } else if (mode == ShuffleMode::Smart) {
            if (player_) {
                forcingShuffleOff_ = true;
                player_->SetShuffle(false);
                forcingShuffleOff_ = false;
            }
            int target = (view_.playing_list_index() >= 0)
                             ? view_.playing_list_index()
                             : (view_.current_list() >= 0 ? view_.current_list() : view_.LibraryListIndex());
            ApplySmartShuffle(target);
        } else {
            RestoreSmartShuffle();
            if (player_)
                player_->SetShuffle(false);
        }
        SyncPlayer();
        SyncQueue();
        Repaint();
        return;
    }
    if (action.type == Action::ToggleRepeat) {
        if (player_)
            player_->SetRepeat(view_.now_playing().repeat);
        SyncPlayer();
        return;
    }
    if (action.type == Action::Seek) {
        if (player_ && !player_->SetPosition(action.position))
            Log("SetPosition", E_FAIL);
        return;
    }
    if (action.type == Action::SetVolume) {
        if (player_) {
            float v = std::max(0.0f, std::min(1.0f, action.volume));
            volumeFading_ = false;
            sleepPauseAfterFade_ = false;
            fadeDuration_ = kFadeSeconds;
            float ducked = 0.0f;
            player_->SetVolume(duck_.Update(v, &ducked) ? ducked : v);
        }
        return;
    }
    if (action.type == Action::OpenList) {
        RecordOpenedList(action.list);
        return;
    }
    if (action.type == Action::AddToQueue || action.type == Action::PlayNext) {
        QueueTrack(action.path, action.type == Action::PlayNext);
        SyncQueue();
        Repaint();
        return;
    }
    PlaylistItem scratch;
    const PlaylistItem* list = action.type == Action::None ? nullptr : view_.ResolvePlaylist(action.list, &scratch);
    if (!list)
        return;
    const bool album = action.list == View::kAlbumList;
    if (album && list->albumTagsPending) {
        pendingAlbumPlay_ = action;
        pendingAlbum_ = view_.current_album();
        return;
    }
    int track = action.track;
    if (action.type == Action::PlayTrack) {
        if (album && !action.path.empty()) {
            auto it = std::find_if(list->tracks.begin(), list->tracks.end(), [&](const TrackItem& item) {
                return EqualsPathIgnoreCase(item.path, action.path);
            });
            track = (int)(it - list->tracks.begin());
        }
        if (track < 0 || track >= (int)list->tracks.size())
            return;
    }
    if (action.type == Action::PlayList && list->kind == L"dj") {
        RestoreSmartShuffle();
        ActivateDj(action.list);
        return;
    }
    if (action.type == Action::PlayList)
        RecordOpenedList(action.list);
    if (list->kind != L"dj") {
        if (dj_.enabled || introMachine_.active())
            DeactivateDj(false);
        else
            SetDjSetMode(false);
    } else if (dj_.enabled) {
        CancelIntro(false);
        CancelBreak(false);
    }
    if (album) {
        RestoreSmartShuffle();
        if (player_ && player_->Shuffle())
            player_->SetShuffle(false);
    }
    view_.SetPlayingListIndex(action.list);
    smartBasePaths_.clear();
    smartAddedPaths_.clear();
    midnight::Playlist* playlist = PreparePlaylist(*list);
    if (!playlist)
        return;
    manualTrackChange_ = true;
    bool ok = false;
    if (action.type == Action::PlayTrack) {
        if (midnight::PlaylistItemPtr item = playlist->Item(track))
            ok = player_->PlayItem(item);
        if (!ok)
            Log("PlayItem", E_FAIL);
        if (smartShuffle_ && list->kind != L"dj")
            ApplySmartShuffle(action.list, playlist);
    } else {
        if (smartShuffle_ && list->kind != L"dj")
            ApplySmartShuffle(action.list, playlist);
        ok = PlayFromTop(playlist);
        if (!ok)
            Log("play list", E_FAIL);
    }
    manualTrackChange_ = false;
    SyncQueue();
    Repaint();
}

void HomeWindow::QueueTrack(const std::wstring& path, bool playNext)
{
    if (path.empty() || !player_)
        return;
    midnight::Playlist* playlist = player_->PlayingPlaylist();
    if (!playlist)
        playlist = player_->ActivePlaylist();
    if (!playlist)
        playlist = player_->CreatePlaylist(L"", true);
    if (!playlist)
        return;
    int insertIn = -1;
    if (playNext) {
        int playingIndex = playlist->PlayingIndex();
        if (playingIndex >= 0)
            insertIn = playingIndex + 1;
    }
    Enqueue(playlist, path, insertIn, playNext);
}

void HomeWindow::Enqueue(midnight::Playlist* playlist, const std::wstring& path, int insertIn, bool first)
{
    std::vector<midnight::PlaylistItemPtr> queued = QueuedItems();
    for (size_t i = queuedCopies_.size(); i-- > 0;) {  // the ones that have been played are ordinary songs now
        if (std::find(queued.begin(), queued.end(), queuedCopies_[i]) == queued.end())
            queuedCopies_.erase(queuedCopies_.begin() + i);
    }
    midnight::PlaylistItemPtr item = playlist->Add(path, insertIn);
    if (!item) {
        Log("Playlist::Add", E_FAIL);
        return;
    }
    player_->Queue().Add(item, first);
    queuedCopies_.push_back(std::move(item));
}

// Takes a song out of the queue, and out of its playlist too when it was only put there to be queued.
void HomeWindow::Unqueue(const midnight::PlaylistItemPtr& item)
{
    player_->Queue().Remove(item);
    auto copy = std::find(queuedCopies_.begin(), queuedCopies_.end(), item);
    if (copy == queuedCopies_.end())
        return;
    queuedCopies_.erase(copy);
    if (midnight::Playlist* playlist = item->Owner())
        playlist->Remove(item);
}

// The open playlist Midnight made for a list, if any.
midnight::Playlist* HomeWindow::FindOwnPlaylist(const std::wstring& name) const
{
    return player_ ? player_->FindPlaylistByName(name) : nullptr;
}

midnight::Playlist* HomeWindow::CreateOwnPlaylist(const std::wstring& name)
{
    midnight::Playlist* playlist = player_ ? player_->CreatePlaylist(name, true) : nullptr;
    if (!playlist) {
        Log("CreatePlaylist", E_FAIL);
        return nullptr;
    }
    return playlist;
}

// The playlist shown for a list: reused (and refilled) when one with the same name is open.
midnight::Playlist* HomeWindow::PreparePlaylist(const PlaylistItem& list)
{
    struct Queued { int place; std::wstring path; bool copy; };
    std::vector<Queued> queued;  // emptying the playlist takes its songs out of the queue: they go back below
    midnight::Playlist* playlist = FindOwnPlaylist(list.name);
    if (playlist) {
        std::vector<midnight::PlaylistItemPtr> all = QueuedItems();
        for (int place = 0; place < (int)all.size(); ++place) {
            const midnight::PlaylistItemPtr& item = all[place];
            if (item && item->Owner() == playlist)
                queued.push_back({place, PlaylistItemPath(item),
                                  std::find(queuedCopies_.begin(), queuedCopies_.end(), item) != queuedCopies_.end()});
        }
        playlist->Clear();
    } else {
        playlist = CreateOwnPlaylist(list.name);
    }
    if (!playlist)
        return nullptr;

    std::vector<std::wstring> paths;
    paths.reserve(list.tracks.size());
    for (const TrackItem& track : list.tracks)
        paths.push_back(track.path);
    playlist->AddList(paths, -1);

    if (!queued.empty()) {
        midnight::PlaybackQueue& queue = player_->Queue();
        for (const Queued& song : queued) {
            int before = queue.Count();
            for (int i = 0; !song.copy && i < playlist->Count() && queue.Count() == before; ++i) {
                if (midnight::PlaylistItemPtr item = playlist->Item(i)) {
                    if (EqualsPathIgnoreCase(PlaylistItemPath(item), song.path))
                        queue.Add(item, false);
                }
            }
            if (queue.Count() == before)
                Enqueue(playlist, song.path, -1, false);
            if (queue.Count() > before && song.place < before)
                queue.MoveAt(before, song.place);
        }
    }
    player_->SetActivePlaylist(playlist);
    return playlist;
}

bool HomeWindow::AppendMusicDir(const std::wstring& folder)
{
    if (dir_.empty() || folder.empty())
        return false;
    SettingsState st = view_.settings();
    const auto key = MusicPathKey(folder);
    for (const auto& existing : st.musicDirs) {
        if (MusicPathKey(existing) == key)
            return false;
    }
    st.musicDirs.push_back(folder);
    view_.SetSettings(st);
    if (!SaveMusicDirsFile(dir_ + L"\\music_dirs.txt", st.musicDirs)) {
        Log("SaveMusicDirsFile", HRESULT_FROM_WIN32(GetLastError()));
        return false;
    }
    return true;
}

void HomeWindow::ImportMediaPaths(const std::vector<std::wstring>& rawPaths, int targetListIndex)
{
    if (rawPaths.empty())
        return;
    bool isUser = (targetListIndex >= 0 && targetListIndex < (int)view_.library.lists.size() &&
                   view_.library.lists[targetListIndex].kind == L"user");
    if (!isUser)
        targetListIndex = view_.EnsureLibraryList();

    bool dirAdded = false;
    if (!isUser && !dir_.empty()) {
        for (const std::wstring& p : rawPaths) {
            DWORD attr = GetFileAttributesW(p.c_str());
            if (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY))
                dirAdded = AppendMusicDir(p) || dirAdded;
        }
        if (dirAdded)
            StartEngineSync();
    }

    std::vector<std::wstring> audioFiles = CollectAudioFilesFromPaths(rawPaths);
    if (audioFiles.empty())
        return;

    std::vector<TrackItem> imported;
    imported.reserve(audioFiles.size());

    if (player_) {
        const PlaylistItem& target = view_.library.lists[targetListIndex];
        midnight::Playlist* pl = FindOwnPlaylist(target.name);
        if (!pl)
            pl = CreateOwnPlaylist(target.name);
        if (pl) {
            std::set<std::wstring> existingInPl;
            int count0 = pl->Count();
            for (int i = 0; i < count0; ++i) {
                if (midnight::PlaylistItemPtr item = pl->Item(i))
                    existingInPl.insert(MusicPathKey(PlaylistItemPath(item)));
            }
            if (count0 == 0 && !target.tracks.empty()) {
                std::vector<std::wstring> seed;
                seed.reserve(target.tracks.size());
                for (const TrackItem& tr : target.tracks) {
                    if (!tr.path.empty()) {
                        seed.push_back(tr.path);
                        existingInPl.insert(MusicPathKey(tr.path));
                    }
                }
                if (!seed.empty())
                    pl->AddList(seed, -1);
            }

            std::vector<std::wstring> toAdd;
            for (const std::wstring& path : audioFiles)
                if (existingInPl.insert(MusicPathKey(path)).second)
                    toAdd.push_back(path);

            int beforeAdd = pl->Count();
            if (!toAdd.empty())
                pl->AddList(toAdd, -1);
            int afterAdd = pl->Count();
            player_->SetActivePlaylist(pl);

            auto readPlaylistTrack = [](const midnight::PlaylistItemPtr& item, const std::wstring& fallbackPath) -> TrackItem {
                std::wstring itemPath = PlaylistItemPath(item);
                TrackItem tr = TrackFromPath(!itemPath.empty() ? itemPath : fallbackPath);
                if (item) {
                    TrackItem info = item->Info();
                    if (!info.title.empty())
                        tr.title = info.title;
                    tr.artist = info.artist;
                    tr.album = info.album;
                    tr.genre = info.genre;
                    tr.bpm = info.bpm;
                    if (info.duration > 0)
                        tr.duration = info.duration;
                }
                return tr;
            };

            for (int i = beforeAdd; i < afterAdd; ++i) {
                if (midnight::PlaylistItemPtr item = pl->Item(i)) {
                    std::wstring fb = (i - beforeAdd < (int)toAdd.size()) ? toAdd[i - beforeAdd] : L"";
                    imported.push_back(readPlaylistTrack(item, fb));
                }
            }
            // Also match any requested files that were already inside the playlist
            std::set<std::wstring> importedPaths;
            for (const auto& track : imported)
                importedPaths.insert(MusicPathKey(track.path));
            for (const std::wstring& path : audioFiles)
                if (importedPaths.insert(MusicPathKey(path)).second)
                    imported.push_back(TrackFromPath(path));
        }
    }
    if (imported.empty()) {
        for (const std::wstring& path : audioFiles)
            imported.push_back(TrackFromPath(path));
    }

    int newlyAdded = view_.AddTracksToPlaylist(targetListIndex, imported);
    if (newlyAdded > 0 && isUser && host_) {
        for (const auto& track : imported)
            if (!track.path.empty())
                importedTagPaths_.insert(track.path);
        RefreshImportedTags();
    }
    if (newlyAdded > 0 && !dir_.empty()) {
        if (isUser) {
            SavePlaylists();
        } else {
            std::vector<TrackItem> saved;
            bool readable = LoadAddedSongsFile(dir_ + L"\\added_songs.tsv", saved) || !FileExists(dir_ + L"\\added_songs.tsv");
            std::set<std::wstring> savedPaths;
            for (const auto& track : saved)
                savedPaths.insert(MusicPathKey(track.path));
            for (const TrackItem& tr : imported)
                if (savedPaths.insert(MusicPathKey(tr.path)).second)
                    saved.push_back(tr);
            if (!readable || !SaveAddedSongsFile(dir_ + L"\\added_songs.tsv", saved))
                Log("SaveAddedSongsFile", HRESULT_FROM_WIN32(GetLastError()));
        }
        StartEngineSync();  // reads the new songs' tags and embedded covers; the view reloads when it is done
    }
    if (view_.page() != View::Page::Playlist || view_.current_list() != targetListIndex)
        view_.OpenPlaylistPage(targetListIndex);
    Repaint();
}

void HomeWindow::RefreshImportedTags()
{
    view_.RefreshAlbumTags();
    if (view_.page() == View::Page::Album)
        Repaint();
    if (pendingAlbumPlay_.type != Action::None) {
        Action action = std::exchange(pendingAlbumPlay_, {});
        if (view_.page() == View::Page::Album && view_.current_album() == pendingAlbum_)
            Perform(action);
    }
    if (!host_ || importedTagPaths_.empty())
        return;
    std::unordered_map<std::wstring, TrackItem> ready;
    for (auto it = importedTagPaths_.begin(); it != importedTagPaths_.end();) {
        TrackItem tags;
        if (host_->ReadTrackInfo(*it, tags)) {
            ready.emplace(*it, std::move(tags));
            it = importedTagPaths_.erase(it);
        } else {
            ++it;
        }
    }
    if (ready.empty())
        return;
    bool changed = false;
    for (auto& list : view_.library.lists) {
        if (list.kind != L"user")
            continue;
        for (auto& track : list.tracks) {
            auto found = ready.find(track.path);
            if (found == ready.end())
                continue;
            const auto& tags = found->second;
            auto fill = [&](auto& field, const auto& value, bool missing) {
                if (missing && field != value) {
                    field = value;
                    changed = true;
                }
            };
            fill(track.title, tags.title, track.title == TrackFromPath(track.path).title);
            fill(track.artist, tags.artist, track.artist.empty());
            fill(track.album, tags.album, track.album.empty());
            fill(track.genre, tags.genre, track.genre.empty());
            fill(track.bpm, tags.bpm, track.bpm <= 0 && tags.bpm > 0);
            fill(track.duration, tags.duration, track.duration <= 0 && tags.duration > 0);
        }
    }
    if (changed) {
        view_.LibraryChanged();
        SavePlaylists();
        Repaint();
    }
}

void HomeWindow::InstallFormDropTarget()
{
    HWND hwnd = window_ ? window_->Handle() : nullptr;
    if (!hwnd || !IsWindow(hwnd))
        return;
    UninstallFormDropTarget();
    DragAcceptFiles(hwnd, TRUE);
    SetPropW(hwnd, L"MidnightHomeWindow", static_cast<HANDLE>(this));
    prevWndProc_ = reinterpret_cast<WNDPROC>(SetWindowLongPtrW(hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(FormWndProc)));
    dropHwnd_ = hwnd;
}

void HomeWindow::UninstallFormDropTarget()
{
    if (!dropHwnd_)
        return;
    if (IsWindow(dropHwnd_)) {
        DragAcceptFiles(dropHwnd_, FALSE);
        if (prevWndProc_)
            SetWindowLongPtrW(dropHwnd_, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(prevWndProc_));
        RemovePropW(dropHwnd_, L"MidnightHomeWindow");
    }
    dropHwnd_ = nullptr;
    prevWndProc_ = nullptr;
}

void HomeWindow::OnDropFiles(HDROP hDrop)
{
    if (!hDrop)
        return;
    UINT count = DragQueryFileW(hDrop, 0xFFFFFFFF, nullptr, 0);
    std::vector<std::wstring> paths;
    paths.reserve(count);
    for (UINT i = 0; i < count; ++i) {
        UINT len = DragQueryFileW(hDrop, i, nullptr, 0);
        if (len > 0) {
            std::wstring p(len + 1, L'\0');
            if (DragQueryFileW(hDrop, i, &p[0], len + 1) > 0) {
                p.resize(len);
                paths.push_back(std::move(p));
            }
        }
    }
    DragFinish(hDrop);
    int target = -1;
    if (view_.page() == View::Page::Playlist && view_.current_list() >= 0 &&
        view_.current_list() < (int)view_.library.lists.size() &&
        view_.library.lists[view_.current_list()].kind == L"user")
        target = view_.current_list();
    ImportMediaPaths(paths, target);
}

LRESULT CALLBACK HomeWindow::FormWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    auto* self = static_cast<HomeWindow*>(GetPropW(hwnd, L"MidnightHomeWindow"));
    WNDPROC prev = self ? self->prevWndProc_ : nullptr;
    if (self && msg == WM_DROPFILES) {
        self->OnDropFiles(reinterpret_cast<HDROP>(wParam));
        return 0;
    }
    if (msg == WM_NCDESTROY && self)
        self->UninstallFormDropTarget();
    return prev ? CallWindowProcW(prev, hwnd, msg, wParam, lParam) : DefWindowProcW(hwnd, msg, wParam, lParam);
}

void HomeWindow::ToCanvas(int& x, int& y) const
{
    // At 125% or 150% display scaling mouse positions arrive in unscaled units while the paint canvas
    // is in real pixels: scale the position up so a click lands where it was aimed
    if (loggedDpi_ > 0 && loggedDpi_ != 96) {
        x = MulDiv(x, loggedDpi_, 96);
        y = MulDiv(y, loggedDpi_, 96);
    }
}

void HomeWindow::LogClick(int x, int y)
{
    // The first few clicks after a scale change go to ui.log with the real cursor position, to confirm the mapping
    HWND hwnd = window_ ? window_->Handle() : nullptr;
    if (clicksLogged_ >= 3 || dir_.empty() || !hwnd)
        return;
    ++clicksLogged_;
    POINT cursor{};
    GetCursorPos(&cursor);
    ScreenToClient(hwnd, &cursor);
    int cx = x, cy = y;
    ToCanvas(cx, cy);
    auto file = OpenUiLog(dir_);
    file << "click " << x << "," << y << " -> canvas " << cx << "," << cy << "; cursor in window " << cursor.x
         << "," << cursor.y << " (dpi " << loggedDpi_ << ")\n";
}

void HomeWindow::OnMouseDoubleClick(midnight::MouseButton button, int x, int y, unsigned)
{
    ToCanvas(x, y);
    if (button != midnight::MouseButton::Left)
        return;
    Action action;
    bool repaint = view_.DoubleClick(x, y, &action);
    if (action.type != Action::None)
        Perform(action);
    if (repaint)
        Repaint();
}

void HomeWindow::OnMouseDown(midnight::MouseButton button, int x, int y, unsigned)
{
    LogClick(x, y);
    ToCanvas(x, y);
    if (button == midnight::MouseButton::Right) {
        if (view_.RightClick(x, y))
            Repaint();
        return;
    }
    if (button != midnight::MouseButton::Left)
        return;
    bool wasDeviceOpen = view_.device_popover_open();
    bool wasSearching = view_.search_focused();
    Action action;
    bool repaint = view_.Click(x, y, &action) || wasSearching != view_.search_focused();
    if (action.type == Action::Seek)
        lastSeekTick_ = GetTickCount64();
    if (action.type != Action::None)
        Perform(action);
    if (!wasDeviceOpen && view_.device_popover_open()) {
        outputPollTick_ = GetTickCount64();
        SyncOutputs();
    }
    if (repaint)
        Repaint();
}

void HomeWindow::OnMouseMove(int x, int y, unsigned)
{
    ToCanvas(x, y);
    Action action;
    bool repaint = view_.MouseMove(x, y, &action);
    if (action.type == Action::Seek) {
        ULONGLONG now = GetTickCount64();
        if (now - lastSeekTick_ >= kSeekThrottleMs) {
            lastSeekTick_ = now;
            Perform(action);
        }
    } else if (action.type != Action::None) {
        Perform(action);
    }
    if (repaint)
        Repaint();
}

void HomeWindow::OnMouseLeave()
{
    if (!view_.dragging() && view_.MouseMove(-1, -1))
        Repaint();
}

void HomeWindow::OnMouseUp(midnight::MouseButton button, int x, int y, unsigned)
{
    ToCanvas(x, y);
    if (button != midnight::MouseButton::Left)
        return;
    Action action;
    bool repaint = view_.MouseUp(x, y, &action);
    if (action.type == Action::Seek)
        lastSeekTick_ = GetTickCount64();
    if (action.type != Action::None)
        Perform(action);
    if (repaint)
        Repaint();
}

void HomeWindow::OnMouseWheel(int delta, int, int, unsigned)
{
    if (view_.Wheel(delta))
        Repaint();
}

// Typing goes to the window, because the search box is drawn by the view and has no native control of its own.
void HomeWindow::OnKeyPress(wchar_t ch)
{
    if (view_.renaming()) {
        Action action;
        bool repaint = view_.TypeRenameChar(ch, &action);
        if (action.type != Action::None)
            Perform(action);
        if (repaint)
            Repaint();
        return;
    }
    if (view_.scrobble_field_focused()) {
        if (view_.TypeScrobbleChar(ch))
            Repaint();
        return;
    }
    if (view_.library_search_open()) {
        if (view_.TypeLibraryChar(ch))
            Repaint();
        return;
    }
    if (!view_.search_focused()) {
        Action action;
        if ((ch == L'q' || ch == L'Q') && view_.QueueSong(&action))
            Perform(action);
        return;
    }
    std::wstring query = view_.query();
    if (ch == L'\b') {
        if (query.empty())
            return;
        query.pop_back();
    } else if (ch >= 32) {
        query.push_back(ch);
    } else {
        return;
    }
    view_.SetQuery(query);
    Repaint();
}

void HomeWindow::OnKeyDown(uint16_t key, unsigned modifiers)
{
    // Ctrl+V pastes, Ctrl+A or Delete clears the box; Escape/Return go to the view.
    if (key == VK_ESCAPE || key == VK_RETURN) {
        Action action;
        bool repaint = view_.KeyDown(key, &action);
        if (action.type != Action::None)
            Perform(action);
        if (repaint)
            Repaint();
        return;
    }
    if (key == VK_DELETE || ((modifiers & midnight::kModCtrl) && key == 'A')) {
        if (view_.renaming()) {
            Action action;
            if (view_.RenameClear(&action))
                Repaint();
        } else if (view_.scrobble_field_focused()) {
            if (view_.ClearScrobbleField())
                Repaint();
        } else if (view_.library_search_open()) {
            if (view_.ClearLibrarySearch())
                Repaint();
        } else if (view_.search_focused()) {
            view_.SetQuery(L"");
            Repaint();
        }
    } else if ((modifiers & midnight::kModCtrl) && key == 'V' && OpenClipboard(nullptr)) {
        if (HANDLE data = GetClipboardData(CF_UNICODETEXT)) {
            if (const wchar_t* text = static_cast<const wchar_t*>(GlobalLock(data))) {
                std::wstring pasted(text);
                GlobalUnlock(data);
                pasted.erase(std::remove_if(pasted.begin(), pasted.end(), [](wchar_t c) { return c < 32; }), pasted.end());
                if (view_.renaming()) {
                    if (view_.RenamePaste(pasted))
                        Repaint();
                } else if (view_.scrobble_field_focused()) {
                    if (view_.ScrobblePaste(pasted))
                        Repaint();
                } else if (view_.library_search_open()) {
                    bool changed = false;
                    for (wchar_t ch : pasted)
                        changed = view_.TypeLibraryChar(ch) || changed;
                    if (changed)
                        Repaint();
                } else if (view_.search_focused()) {
                    view_.SetQuery(view_.query() + pasted);
                    Repaint();
                }
            }
        }
        CloseClipboard();
    }
}

void HomeWindow::WriteDjOff(bool off)
{
    if (!dir_.empty())
        SetFlagFile(dir_ + L"\\dj_off", off);
}

void HomeWindow::RecordOpenedList(int listIndex)
{
    if (dir_.empty() || listIndex < 0 || listIndex >= (int)view_.library.lists.size())
        return;
    const PlaylistItem& list = view_.library.lists[listIndex];
    if (list.kind != L"mood")
        return;
    time_t now = time(nullptr);
    tm local{};
    localtime_s(&local, &now);
    wchar_t dayBuf[16];
    swprintf(dayBuf, 16, L"%04d-%02d-%02d", local.tm_year + 1900, local.tm_mon + 1, local.tm_mday);
    if (!AppendOpenedEventFile(dir_ + L"\\opened_lists.jsonl", dayBuf, list.name, list.subtitle))
        Log("AppendOpenedEventFile", HRESULT_FROM_WIN32(GetLastError()));
}

void HomeWindow::SetDjSetMode(bool active, const std::vector<TrackItem>& tracks)
{
    setMode_ = active && dj_.enabled;
    djSetTracks_.clear();
    if (setMode_) {
        djSetTracks_.reserve(tracks.size());
        for (const TrackItem& tr : tracks)
            if (!tr.path.empty())
                djSetTracks_.push_back(tr.path);
    }
    if (!dir_.empty())
        SetFlagFile(dir_ + L"\\dj_set", setMode_);
    dj_.setActive = setMode_;
    if (view_.SetDj(dj_))
        Repaint();
}

std::wstring HomeWindow::CurrentTrackPath() const
{
    if (!view_.now_playing().path.empty())
        return view_.now_playing().path;
    if (player_) {
        TrackItem info;
        if (player_->CurrentTrackInfo(info) && !info.path.empty())
            return info.path;
        if (midnight::PlaylistItemPtr item = player_->CurrentItem()) {
            std::wstring p = PlaylistItemPath(item);
            if (!p.empty())
                return p;
        }
    }
    return {};
}

bool HomeWindow::IsRepeatEnabled() const
{
    return player_ ? player_->Repeat() : view_.now_playing().repeat;
}

std::wstring HomeWindow::ResolveNextSongPath(const std::wstring& currentPath) const
{
    bool repeat = IsRepeatEnabled();
    midnight::Playlist* playlist = nullptr;
    int currentIndex = -1;
    if (player_) {
        if (midnight::PlaylistItemPtr queued = player_->Queue().Item(0))
            return PlaylistItemPath(queued);
        if (midnight::PlaylistItemPtr item = player_->CurrentItem()) {
            currentIndex = item->Index();
            playlist = item->Owner();
        }
        if (!playlist)
            playlist = player_->PlayingPlaylist();
    }
    if (playlist) {
        if (currentIndex < 0)
            currentIndex = playlist->PlayingIndex();
        int count = playlist->Count();
        int nextIdx = (currentIndex >= 0 && currentIndex + 1 < count) ? (currentIndex + 1)
                    : (repeat && currentIndex >= 0 && currentIndex + 1 == count && count > 0) ? 0
                    : -1;
        if (nextIdx >= 0) {
            if (midnight::PlaylistItemPtr nextItem = playlist->Item(nextIdx)) {
                std::wstring nextPath = PlaylistItemPath(nextItem);
                if (!nextPath.empty())
                    return nextPath;
            }
        }
        std::vector<std::wstring> paths;
        paths.reserve(count);
        for (int i = 0; i < count; ++i) {
            if (midnight::PlaylistItemPtr pi = playlist->Item(i))
                paths.push_back(PlaylistItemPath(pi));
        }
        std::wstring found = FindNextTrackPath(paths, currentIndex, currentPath, repeat);
        if (!found.empty())
            return found;
    }
    if (setMode_)
        return FindNextTrackPath(djSetTracks_, -1, currentPath, repeat);
    return {};
}

bool HomeWindow::IsCurrentPlaylistDj(const std::wstring& path) const
{
    auto checkPlaylist = [&](midnight::Playlist* playlist) -> int {
        if (!playlist)
            return -1;
        const std::wstring& id = playlist->Id();
        const std::wstring& name = playlist->Name();
        if (!djPlaylistId_.empty() && !id.empty())
            return EqualsPathIgnoreCase(id, djPlaylistId_) ? 1 : 0;
        if (!name.empty())
            return EqualsPathIgnoreCase(name, L"DJ") ? 1 : 0;
        return -1;
    };

    if (player_) {
        if (midnight::PlaylistItemPtr item = player_->CurrentItem()) {
            std::wstring itemPath = PlaylistItemPath(item);
            if (midnight::Playlist* itemPl = item->Owner()) {
                bool sameTrack = itemPath.empty() || path.empty() || EqualsPathIgnoreCase(itemPath, path);
                int match = sameTrack ? checkPlaylist(itemPl) : -1;
                if (match >= 0)
                    return match == 1;
            }
        }
        if (midnight::Playlist* playingPl = player_->PlayingPlaylist()) {
            int match = checkPlaylist(playingPl);
            if (match >= 0)
                return match == 1;
        }
    }
    return IsInDjSet(path);
}

bool HomeWindow::IsInDjSet(const std::wstring& path) const
{
    for (const std::wstring& item : djSetTracks_) {
        if (EqualsPathIgnoreCase(item, path))
            return true;
    }
    return false;
}

void HomeWindow::StartLyricsFetch(const std::wstring& path)
{
    // The engine finds lyrics in the song's tags or online and lists them in lyrics\index.tsv, where the lyrics view
    // picks them up; a song that already has them returns at once
    std::wstring engine = ReadFirstLine(dir_ + L"\\engine_path.txt");
    if (engine.empty() || path.empty())
        return;
    std::wstring command = PythonCommand(L"lyrics.py --song \"" + path + L"\"");
    STARTUPINFOW startup{sizeof(startup)};
    PROCESS_INFORMATION process{};
    if (LaunchEngineProcess(command, engine, CREATE_NO_WINDOW | DETACHED_PROCESS | BELOW_NORMAL_PRIORITY_CLASS, startup, process)) {
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
    }
}

void HomeWindow::OnTrackStart(const std::wstring& path)
{
    StartLyricsFetch(path);
    if (preparingDj_ || startingDjPlayback_)
        return;
    if (breakMachine_.active())
        CancelBreak(false);
    if (dj_.enabled || introMachine_.active()) {
        bool inSet = setMode_ && IsCurrentPlaylistDj(path);
        if (!inSet) {
            DeactivateDj(false);
            return;
        }
    }
    if (resumeOnNextTrackStart_) {
        resumeOnNextTrackStart_ = false;
        if (player_ && player_->State() != midnight::PlayerState::Playing)
            player_->Resume();
    }
    if (!open_ || !dj_.enabled || path.empty() || dir_.empty())
        return;
    if (!suppressedIntroPath_.empty() && !EqualsPathIgnoreCase(suppressedIntroPath_, path))
        suppressedIntroPath_.clear();
    DjLine line;
    // The intro made ahead for this song: speak it the moment the song begins, so the music never plays first
    DjLine ready;
    if (suppressedIntroPath_.empty() &&
        ParseDjLine(ReadFileBytes(dir_ + L"\\dj_next.json"), lastLineId_, ready) &&
        UseReadyIntro(ready, path, FileExists(ready.audio))) {
        lastLineId_ = ready.id;
        TriggerDjLine(ready);
        return;
    }
    // Any other intro already in the stock (the listener skipped faster than dj_next.json could follow): speak it
    // now, and swallow the engine's copy of the same line when it arrives a moment later
    if (suppressedIntroPath_.empty() &&
        FindReadyIntro(ReadFileBytes(dir_ + L"\\dj_cache\\ready.tsv"), path, ready) && FileExists(ready.audio)) {
        suppressedIntroPath_ = path;
        TriggerDjLine(ready);
        return;
    }
    if (ParseDjLine(ReadFileBytes(dir_ + L"\\dj_line.json"), lastLineId_, line)) {
        lastLineId_ = line.id;
        if (!suppressedIntroPath_.empty() && EqualsPathIgnoreCase(line.path, suppressedIntroPath_)) {
            suppressedIntroPath_.clear();
            return;
        }
        if (EqualsPathIgnoreCase(line.path, path))
            TriggerDjLine(line);
    }
}

void HomeWindow::OnStreamEnd(int flags)
{
    if (preparingDj_ || startingDjPlayback_)
        return;
    if (breakMachine_.active())
        CancelBreak(false);
    if ((flags & midnight::kStreamEndOfPlaylist) && !(flags & midnight::kStreamEndHasNextTrack) &&
        dj_.enabled && !introMachine_.active())
        DeactivateDj(false);
    if (sleepEndOfTrack_ && !manualTrackChange_) {
        sleepEndOfTrack_ = false;
        view_.ClearSleepTimer();
        StartSleepFadeOut();
        Repaint();
    }
}

void HomeWindow::OnPlaybackStopped()
{
    if (preparingDj_ || startingDjPlayback_)
        return;
    if (breakMachine_.active())
        CancelBreak(false);
    if (sleepPauseAfterFade_) {
        sleepPauseAfterFade_ = false;
        volumeFading_ = false;
        fadeDuration_ = kFadeSeconds;
        if (player_)
            player_->SetVolume(sleepSavedVol_);
    }
}

void HomeWindow::DuckVolume()
{
    if (!player_ || duck_.active())
        return;
    float ducked = 0.0f;
    if (duck_.Begin(player_->Volume(), &ducked))
        player_->SetVolume(ducked);
}

void HomeWindow::RestoreVolume()
{
    float restore = 0.0f;
    if (player_ && duck_.End(&restore))
        player_->SetVolume(restore);
    if (player_ && volumeFading_)
        player_->SetVolume(sleepPauseAfterFade_ ? sleepSavedVol_ : fadeTo_);
    volumeFading_ = false;
    sleepPauseAfterFade_ = false;
    fadeDuration_ = kFadeSeconds;
}

void HomeWindow::FadeVolumeBack()
{
    float restore = 0.0f;
    if (!player_ || !duck_.End(&restore))
        return;
    fadeFrom_ = player_->Volume();
    fadeTo_ = restore;
    fadeDuration_ = kFadeSeconds;
    sleepPauseAfterFade_ = false;
    fadeStartTick_ = GetTickCount64();
    volumeFading_ = true;
    if (!djTimerId_)
        StartDjTimer();
}

void HomeWindow::StepVolumeFade(ULONGLONG now)
{
    if (!volumeFading_ || !player_)
        return;
    double elapsed = (now - fadeStartTick_) / 1000.0;
    player_->SetVolume(FadeVolume(fadeFrom_, fadeTo_, elapsed, fadeDuration_));
    if (elapsed >= fadeDuration_) {
        volumeFading_ = false;
        fadeDuration_ = kFadeSeconds;
        if (sleepPauseAfterFade_) {
            sleepPauseAfterFade_ = false;
            if (player_->State() == midnight::PlayerState::Playing)
                player_->Pause();
            player_->SetVolume(sleepSavedVol_);
            SyncPlayer();
        }
    }
}

void HomeWindow::ApplyEffects(const DjBreakMachine::Effects& e)
{
    if (e.stopWav && wav_)
        wav_->Stop();
    if (e.duck)
        DuckVolume();
    if (e.unduck)
        FadeVolumeBack();
}

void HomeWindow::TriggerDjLine(const DjLine& line)
{
    if (!djTimerId_)
        StartDjTimer();
    bool hasWav = (djTimerId_ != 0) && !line.audio.empty() && FileExists(line.audio);
    dj_.caption = line.text;
    dj_.captionAge = 0.0;
    dj_.speaking = true;

    DjBreakMachine::Effects ef = breakMachine_.BeginBreak(hasWav);
    ApplyEffects(ef);
    if (ef.startWav) {
        bool wavOk = wav_ && wav_->Start(line.audio, player_);
        DjBreakMachine::Effects ef2 = breakMachine_.OnWavResult(wavOk);
        ApplyEffects(ef2);
        if (wavOk) {
            dj_.level = wav_->CurrentLevel(dj_.clock);
        } else if (ef2.startSapi) {
            ApplyEffects(breakMachine_.OnSapiResult(false));
            dj_.level = DjSynthesizeLevel(dj_.clock);
        }
    } else if (ef.startSapi) {
        ApplyEffects(breakMachine_.OnSapiResult(false));
        dj_.level = DjSynthesizeLevel(dj_.clock);
    }
    if (view_.SetDj(dj_))
        Repaint();
}

void HomeWindow::CancelBreak(bool allowResume)
{
    ApplyEffects(breakMachine_.Cancel(allowResume));
    dj_.speaking = false;
    dj_.level = 0.0;
}

void HomeWindow::CloseDjProcess(bool terminate)
{
    if (djProcess_) {
        if (terminate && WaitForSingleObject(djProcess_, 0) == WAIT_TIMEOUT) {
            TerminateProcess(djProcess_, 0);
            WaitForSingleObject(djProcess_, 500);
        }
        CloseHandle(djProcess_);
        djProcess_ = nullptr;
        djProcessPath_.clear();
        introProcessOwned_ = false;
    }
}

bool HomeWindow::LaunchDjProcess(const std::wstring& songPath, const std::wstring& prevPath, bool adoptIfSamePath, bool replaceExisting)
{
    if (dir_.empty() || songPath.empty())
        return false;
    if (djProcess_) {
        if (WaitForSingleObject(djProcess_, 0) == WAIT_TIMEOUT) {
            if (adoptIfSamePath && EqualsPathIgnoreCase(djProcessPath_, songPath)) {
                introProcessOwned_ = true;
                return true;
            }
            if (!replaceExisting)
                return false;
            TerminateProcess(djProcess_, 0);
            WaitForSingleObject(djProcess_, 500);
        }
        CloseHandle(djProcess_);
        djProcess_ = nullptr;
        djProcessPath_.clear();
        introProcessOwned_ = false;
    }
    std::wstring engine = ReadFirstLine(dir_ + L"\\engine_path.txt");
    if (engine.empty())
        return false;
    std::wstring command = BuildDjCommand(songPath, prevPath);
    if (command.empty())
        return false;
    STARTUPINFOW startup{sizeof(startup)};
    PROCESS_INFORMATION process{};
    if (!LaunchEngineProcess(command, engine, CREATE_NO_WINDOW, startup, process))
        return false;
    CloseHandle(process.hThread);
    djProcess_ = process.hProcess;
    djProcessPath_ = songPath;
    introProcessOwned_ = adoptIfSamePath;
    return true;
}

void HomeWindow::StartPrepDj(const std::wstring& songPath, const std::wstring& prevPath)
{
    if (dir_.empty() || songPath.empty())
        return;
    if (GetFileAttributesW((dir_ + L"\\dj_off").c_str()) != INVALID_FILE_ATTRIBUTES)
        return;
    if (dj_.enabled && introMachine_.active())
        return;
    LaunchDjProcess(songPath, prevPath, false, false);
}

bool HomeWindow::LaunchIntroDj(const std::wstring& songPath, const std::wstring& prevPath)
{
    return LaunchDjProcess(songPath, prevPath, true, true);
}

void HomeWindow::SendNextTrack(bool resumeOnStart)
{
    pausedForIntro_ = false;
    resumeOnNextTrackStart_ = resumeOnStart;
    if (player_) {
        startingDjPlayback_ = true;
        player_->Next();
        startingDjPlayback_ = false;
    }
    if (resumeOnStart && player_ && player_->State() == midnight::PlayerState::Paused)
        player_->Resume();
}

void HomeWindow::StartPendingDjPlayback()
{
    CloseDjProcess(introProcessOwned_);
    pausedForIntro_ = false;
    if (!pendingDjPlaylist_ || !player_) {
        pendingDjPlaylist_ = nullptr;
        return;
    }
    midnight::Playlist* playlist = pendingDjPlaylist_;
    pendingDjPlaylist_ = nullptr;
    startingDjPlayback_ = true;
    bool ok = PlayFromTop(playlist);
    startingDjPlayback_ = false;
    if (!ok)
        Log("play DJ list", E_FAIL);
}

// Starts the first song of the list from the top.
bool HomeWindow::PlayFromTop(midnight::Playlist* playlist)
{
    if (!player_ || !playlist)
        return false;
    if (playlist->Count() > 0) {
        if (midnight::PlaylistItemPtr first = playlist->Item(0)) {
            if (player_->PlayItem(first))
                return true;
        }
    }
    return player_->PlayList(playlist);
}

void HomeWindow::ApplyIntroEffects(const DjIntroMachine::Effects& e, const DjLine* line)
{
    if (e.stopWav && wav_)
        wav_->Stop();
    if (e.startWav && line) {
        bool wavOk = wav_ && wav_->Start(line->audio);
        DjIntroMachine::Effects ef2 = introMachine_.OnWavResult(wavOk);
        if (wavOk) {
            introSpeechStartTick_ = GetTickCount64();
            dj_.speaking = true;
            dj_.level = wav_->CurrentLevel(dj_.clock);
        }
        ApplyIntroEffects(ef2, line);
        return;
    }
    if (e.startSapi && line) {
        // A line without Midnight's own recording is not read by another voice: it sounded like a different person
        ApplyIntroEffects(introMachine_.OnSapiResult(false), line);
        return;
    }
    if (e.startPlayback) {
        dj_.speaking = false;
        dj_.level = 0.0;
        dj_.art = true;
        introTrackPath_.clear();
        StartPendingDjPlayback();
    }
}

void HomeWindow::CancelIntro(bool allowResume)
{
    CloseDjProcess(introProcessOwned_);
    pendingDjPlaylist_ = nullptr;
    resumeOnNextTrackStart_ = false;
    introTrackPath_.clear();
    DjIntroMachine::Effects ef = introMachine_.Cancel();
    if (ef.stopWav && wav_)
        wav_->Stop();
    dj_.speaking = false;
    dj_.level = 0.0;
    if (allowResume && pausedForIntro_ && player_)
        player_->Resume();
    pausedForIntro_ = false;
}

void HomeWindow::FinishIntroAndPlay()
{
    DjIntroMachine::Effects ef = introMachine_.Cancel();
    if (ef.stopWav && wav_)
        wav_->Stop();
    dj_.speaking = false;
    dj_.level = 0.0;
    dj_.art = true;
    if (!introTrackPath_.empty())
        suppressedIntroPath_ = introTrackPath_;
    introTrackPath_.clear();
    StartPendingDjPlayback();
    if (view_.SetDj(dj_))
        Repaint();
    SyncPlayer();
}

void HomeWindow::DisableShuffleForDj()
{
    if (smartShuffle_)
        RestoreSmartShuffle();
    if (!player_)
        return;
    bool current = player_->Shuffle();
    if (!hasSavedShuffle_) {
        savedShuffle_ = current;
        hasSavedShuffle_ = true;
    }
    if (current) {
        forcingShuffleOff_ = true;
        player_->SetShuffle(false);
        forcingShuffleOff_ = false;
    }
}

void HomeWindow::RestoreShuffle()
{
    if (!hasSavedShuffle_)
        return;
    bool restore = savedShuffle_;
    hasSavedShuffle_ = false;
    savedShuffle_ = false;
    if (player_) {
        restoringShuffle_ = true;
        player_->SetShuffle(restore);
        restoringShuffle_ = false;
    }
}

void HomeWindow::TriggerDjNext()
{
    if (breakMachine_.active())
        CancelBreak(false);

    // No intro is ready for the next song: skip at once. Pausing the music to wait for one made every skip stall.
    SendNextTrack(pausedForIntro_);
    SyncPlayer();
}

void HomeWindow::ActivateDj(int listIndex)
{
    if (WarmUpDj() || (warmStarted_ && !dj_.ready)) {
        pendingActivate_ = true;
        view_.SetDj(dj_);
        StartDjTimer();
        Repaint();
        return;
    }
    CancelBreak(false);
    bool wasPausedForIntro = pausedForIntro_;
    pausedForIntro_ = false;
    CancelIntro(false);
    pausedForIntro_ = wasPausedForIntro;

    const PlaylistItem* djList = nullptr;
    if (listIndex >= 0 && listIndex < (int)view_.library.lists.size() &&
        view_.library.lists[listIndex].kind == L"dj") {
        djList = &view_.library.lists[listIndex];
    } else {
        for (const PlaylistItem& item : view_.library.lists) {
            if (item.kind == L"dj" && !item.tracks.empty()) {
                djList = &item;
                break;
            }
        }
    }

    preparingDj_ = true;
    djPlaylistId_.clear();
    if (djList && !djList->tracks.empty()) {
        PlaylistItem djCopy = *djList;
        djCopy.name = L"DJ";
        pendingDjPlaylist_ = PreparePlaylist(djCopy);
        if (pendingDjPlaylist_)
            djPlaylistId_ = pendingDjPlaylist_->Id();
    }
    preparingDj_ = false;

    WriteDjOff(false);
    DisableShuffleForDj();
    dj_.enabled = true;
    dj_.speaking = false;
    dj_.art = false;
    dj_.level = 0.0;
    dj_.caption.clear();
    dj_.captionAge = 0.0;
    dj_.clock = 0.0;
    ULONGLONG now = GetTickCount64();
    djStartTick_ = now;
    djLastTick_ = now;
    djLastPollTick_ = now;
    suppressedIntroPath_.clear();
    resumeOnNextTrackStart_ = false;

    if (!djList || djList->tracks.empty()) {
        SetDjSetMode(false);
        view_.SetDj(dj_);
        StartDjTimer();
        Repaint();
        SyncPlayer();
        return;
    }

    SetDjSetMode(true, djList->tracks);

    if (!pausedForIntro_ && player_ && player_->State() == midnight::PlayerState::Playing) {
        if (player_->Pause())
            pausedForIntro_ = true;
    }

    DjLine existing;
    bool haveExisting = ParseDjLine(ReadFileBytes(dir_ + L"\\dj_line.json"), 0, existing);
    introTrackPath_ = djList->tracks[0].path;
    bool introReady = false;
    lastLineId_ = DjSeenIdOnStart(haveExisting, existing, introTrackPath_, haveExisting && FileExists(existing.audio), lastLineId_, &introReady);

    DjIntroMachine::Effects ef = introMachine_.Begin(!introTrackPath_.empty());
    if (ef.startDj) {
        bool launched = introReady || LaunchIntroDj(introTrackPath_);
        introStartTick_ = GetTickCount64();
        if (!launched)
            introTrackPath_.clear();
        ApplyIntroEffects(introMachine_.OnLaunchResult(launched));
    } else {
        introTrackPath_.clear();
        StartPendingDjPlayback();
    }

    view_.SetDj(dj_);
    StartDjTimer();
    Repaint();
    SyncPlayer();
}

void HomeWindow::DeactivateDj(bool allowResume)
{
    pendingActivate_ = false;
    dj_.warming = false;
    CancelIntro(allowResume);
    CancelBreak(allowResume);
    RestoreVolume();
    RestoreShuffle();
    djPlaylistId_.clear();
    WriteDjOff(true);
    dj_.enabled = false;
    dj_.speaking = false;
    dj_.art = false;
    dj_.level = 0.0;
    dj_.caption.clear();
    dj_.captionAge = 0.0;
    suppressedIntroPath_.clear();
    SetDjSetMode(false);
    ReleaseDjModels();
    StartDjTimer();
    Repaint();
    SyncPlayer();
}

void HomeWindow::StartDjTimer()
{
    StopDjTimer();
    if (!open_)
        return;
    UINT interval = animFast_ ? 16 : (dj_.enabled || spectrumLive_ ? 33 : (lyricsLive_ ? 50 : 250));
    djTimerId_ = SetTimer(nullptr, 0, interval, DjTimerProc);
}

void HomeWindow::StepSpectrum()
{
    HWND window = host_ && window_ ? window_->Handle() : nullptr;
    const ULONGLONG tick = GetTickCount64();
    const double seconds = spectrumTick_ ? std::clamp((tick - spectrumTick_) / 1000.0, 0.001, 0.2) : 1.0 / 30;
    spectrumTick_ = tick;
    bool live = window && !IsIconic(window) && view_.SetSpectrum(host_->Spectrum(), seconds);
    if (live)
        DrawVisuals();
    if (window && (live || spectrumLive_)) {  // also once more when they have come to rest
        HDC dc = GetDC(window);
        view_.PaintSpectrum(dc);
        ReleaseDC(window, dc);
    }
    if (live != spectrumLive_) {
        spectrumLive_ = live;
        StartDjTimer();
    }
}

// projectM sits beside Midnight.exe in visuals\, with its presets; without it Midnight draws its own picture.
void HomeWindow::DrawVisuals()
{
    int width = 0, height = 0;
    unsigned int* pixels = view_.PictureBuffer(width, height);
    if (!pixels)
        return;
    if (!visualsTried_) {
        visualsTried_ = true;
        wchar_t exe[MAX_PATH]{};
        GetModuleFileNameW(nullptr, exe, MAX_PATH);
        std::wstring folder = exe;
        folder = folder.substr(0, folder.find_last_of(L'\\')) + L"\\visuals";
        HMODULE dll = LoadLibraryW((folder + L"\\midnight_visuals.dll").c_str());
        auto create = dll ? (void* (*)(const wchar_t*))GetProcAddress(dll, "mv_create") : nullptr;
        visualsFrame_ = dll ? (decltype(visualsFrame_))GetProcAddress(dll, "mv_frame") : nullptr;
        visualsDestroy_ = dll ? (decltype(visualsDestroy_))GetProcAddress(dll, "mv_destroy") : nullptr;
        if (create && visualsFrame_ && visualsDestroy_)
            visuals_ = create((folder + L"\\presets").c_str());
    }
    if (!visuals_) {
        view_.DrawTunnel();
        return;
    }
    float sound[576 * 2];
    int frames = host_->Waveform(sound, 576);
    visualsFrame_(visuals_, sound, frames, width, height, pixels);
}

void HomeWindow::CloseVisuals()
{
    if (visuals_)
        visualsDestroy_(visuals_);
    visuals_ = nullptr;
    visualsTried_ = false;
}

void HomeWindow::StopDjTimer()
{
    if (djTimerId_) {
        KillTimer(nullptr, djTimerId_);
        djTimerId_ = 0;
    }
}

void HomeWindow::UpdateDjReady(ULONGLONG now)
{
    if (dj_.ready || QuestionOpen() || now - readyCheckTick_ < 500)
        return;
    readyCheckTick_ = now;
    bool marker = GetFileAttributesW((dir_ + L"\\dj_ready").c_str()) != INVALID_FILE_ATTRIBUTES;
    if (DjReadyNow(voiceExpected_, marker, (now - openTick_) / 1000.0)) {
        dj_.ready = true;
        dj_.warming = false;
        view_.SetDj(dj_);
        Repaint();
        if (pendingActivate_) {
            // The engine built a fresh DJ set for this session: read it before starting, so the DJ plays new songs
            pendingActivate_ = false;
            Reload();
            ActivateDj(-1);
        }
    }
}

void HomeWindow::OnDjTimer()
{
    if (!open_) {
        StopDjTimer();
        return;
    }
    ULONGLONG now = GetTickCount64();
    CheckEngineSync();
    CheckStats();
    CheckScrobble();
    if (now - phoneTick_ >= 500) {
        phoneTick_ = now;
        CheckPhoneSync();
    }
    StepSpectrum();
    UpdateDjReady(now);
    StepVolumeFade(now);
    double dt = (now - djLastTick_) / 1000.0;
    if (dt < 0.0 || dt > 1.0)
        dt = dj_.enabled ? 0.033 : 0.250;
    djLastTick_ = now;
    if (dj_.enabled)
        dj_.clock = (now - djStartTick_) / 1000.0;

    bool startedThisTick = false;
    if (dj_.enabled && introMachine_.active()) {
        if (introMachine_.state() == DjIntroMachine::State::Waiting) {
            bool processDone = !djProcess_ || WaitForSingleObject(djProcess_, 0) == WAIT_OBJECT_0;
            if (processDone)
                CloseDjProcess(false);
            DjLine line;
            bool pollNow = now - introPollTick_ >= 100;
            if (pollNow)
                introPollTick_ = now;
            if (pollNow && !dir_.empty() && ParseDjLine(ReadFileBytes(dir_ + L"\\dj_line.json"), lastLineId_, line) &&
                EqualsPathIgnoreCase(line.path, introTrackPath_)) {
                lastLineId_ = line.id;
                bool hasWav = !line.audio.empty() && FileExists(line.audio);
                dj_.caption = line.text;
                dj_.captionAge = 0.0;
                dj_.speaking = true;
                ApplyIntroEffects(introMachine_.OnLineReady(hasWav), &line);
                startedThisTick = introMachine_.active();
            } else {
                double waitElapsed = (now - introStartTick_) / 1000.0;
                DjIntroMachine::Effects ef = introMachine_.PollWait(waitElapsed, processDone);
                if (ef.startPlayback) {
                    if (!processDone)
                        suppressedIntroPath_ = introTrackPath_;
                    ApplyIntroEffects(ef);
                }
            }
        } else {
            dj_.captionAge += dt;
            bool wavDone = introMachine_.state() == DjIntroMachine::State::Wav && (!wav_ || wav_->IsDone());
            bool sapiDone = introMachine_.state() == DjIntroMachine::State::Sapi;
            if (introMachine_.state() == DjIntroMachine::State::Wav && !wavDone && wav_)
                dj_.level = wav_->CurrentLevel(dj_.clock);
            else
                dj_.level = DjSynthesizeLevel(dj_.clock);
            double speechElapsed = (now - introSpeechStartTick_) / 1000.0;
            ApplyIntroEffects(introMachine_.PollSpeech(wavDone, sapiDone, speechElapsed));
        }
    } else {
        if (now - djLastPollTick_ >= 500) {
            djLastPollTick_ = now;
            if (dj_.enabled && !breakMachine_.active() && !dir_.empty()) {
                DjLine line;
                if (ParseDjLine(ReadFileBytes(dir_ + L"\\dj_line.json"), lastLineId_, line)) {
                    if (!suppressedIntroPath_.empty() && EqualsPathIgnoreCase(line.path, suppressedIntroPath_)) {
                        lastLineId_ = line.id;
                        suppressedIntroPath_.clear();
                    } else if (!view_.now_playing().path.empty() &&
                               view_.now_playing().state != (int)midnight::PlayerState::Stopped &&
                               EqualsPathIgnoreCase(line.path, view_.now_playing().path)) {
                        lastLineId_ = line.id;
                        if (DjMayTalkAt(view_.now_playing().position)) {
                            TriggerDjLine(line);
                            startedThisTick = true;
                        }
                    }
                }
            }
        }
        if (!startedThisTick && dj_.speaking) {
            dj_.captionAge += dt;
            bool wavDone = breakMachine_.mode() == DjBreakMachine::Mode::Wav && (!wav_ || wav_->IsDone());
            bool sapiDone = breakMachine_.mode() == DjBreakMachine::Mode::Sapi;
            double fallbackDuration = std::max(2.5, dj_.caption.size() / 28.0 + 1.2);
            if (breakMachine_.mode() == DjBreakMachine::Mode::Wav && !wavDone && wav_)
                dj_.level = wav_->CurrentLevel(dj_.clock);
            else
                dj_.level = DjSynthesizeLevel(dj_.clock);
            ApplyEffects(breakMachine_.Poll(wavDone, sapiDone, dj_.captionAge, fallbackDuration));
            if (!breakMachine_.active()) {
                dj_.speaking = false;
                dj_.level = 0.0;
            }
        } else if (!startedThisTick && dj_.enabled && !dj_.caption.empty() &&
                   DjRevealCount(dj_.caption, dj_.captionAge) < dj_.caption.size()) {
            dj_.captionAge += dt;
        }
    }

    if (view_.NeedsLyricsPoll() && now - lyricsPollTick_ >= 2000) {
        lyricsPollTick_ = now;
        if (view_.RefreshLyrics())
            Repaint();
    }
    bool dirty = view_.Advance();
    if (view_.ConsumeSleepFired())
        StartSleepFadeOut();
    if (view_.SetDj(dj_) || dirty)
        Repaint();
    bool fast = view_.Animating() || volumeFading_;
    bool lyricsLive = view_.NeedsLyricsLiveTimer();
    if (fast != animFast_ || lyricsLive != lyricsLive_) {
        animFast_ = fast;
        lyricsLive_ = lyricsLive;
        StartDjTimer();
    }
    if (startedThisTick || now - syncTick_ >= 250) {
        syncTick_ = now;
        SyncPlayer();
    }
    if (now - outputPollTick_ >= kOutputPollMs) {
        outputPollTick_ = now;
        SyncOutputs();
    }
}

void CALLBACK HomeWindow::DjTimerProc(HWND, UINT, UINT_PTR, DWORD)
{
    if (g_djWindow)
        g_djWindow->OnDjTimer();
}
