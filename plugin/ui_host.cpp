#include "ui_text.h"
#include "ui_host.h"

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

const wchar_t* const kMenuId = L"aimp.midnight.home";
const wchar_t kMiniPlayerClass[] = L"MidnightMiniPlayer";
const int kFormWidth = 1180, kFormHeight = 780;
const ULONGLONG kSeekThrottleMs = 60;
HomeWindow* g_djWindow = nullptr;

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

std::wstring GetPropString(IAIMPPropertyList* list, int id)
{
    IAIMPString* value = nullptr;
    std::wstring result;
    if (list && SUCCEEDED(list->GetValueAsObject(id, IID_IAIMPString, (void**)&value)) && value) {
        const TChar* data = value->GetData();
        int length = value->GetLength();
        if (data && length > 0)
            result.assign(data, length);
        value->Release();
    }
    return result;
}

std::wstring PlaylistItemPath(IAIMPPlaylistItem* item)
{
    if (!item)
        return {};
    std::wstring path = GetPropString(item, AIMP_PLAYLISTITEM_PROPID_FILENAME);
    if (path.empty()) {
        IAIMPFileInfo* info = nullptr;
        if (SUCCEEDED(item->GetValueAsObject(AIMP_PLAYLISTITEM_PROPID_FILEINFO, IID_IAIMPFileInfo, (void**)&info)) && info) {
            path = GetPropString(info, AIMP_FILEINFO_PROPID_FILENAME);
            if (path.empty())
                path = GetPropString(info, AIMP_FILEINFO_PROPID_URL);
            info->Release();
        }
    }
    return path;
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

    bool Start(const std::wstring& path)
    {
        Stop();
        std::string bytes = ReadFileBytes(path);
        if (!ParseWavBytes(bytes, wav_) || wav_.pcm.size() > 64 * 1024 * 1024) {
            wav_ = {};
            return false;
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
        if (!out_)
            return true;
        if (hdr_.dwFlags & WHDR_DONE)
            return true;
        double maxSec = std::max(3.0, wav_.durationSeconds() + 5.0);
        return (GetTickCount64() - startTick_) / 1000.0 >= maxSec;
    }

    double CurrentLevel(double fallbackClock) const
    {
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
    HWAVEOUT out_ = nullptr;
    WAVEHDR hdr_{};
    bool prepared_ = false;
    WavData wav_;
    ULONGLONG startTick_ = 0;
};

HomeWindow::HomeWindow() : wav_(new WavPlayer()) {}
HomeWindow::~HomeWindow() = default;

HRESULT WINAPI HomeWindow::QueryInterface(REFIID id, LPVOID* object)
{
    *object = nullptr;
    if (id == IID_IUnknown || id == IID_IAIMPActionEvent)
        *object = static_cast<IAIMPActionEvent*>(this);
    else if (id == IID_IAIMPUIFormEvents)
        *object = static_cast<IAIMPUIFormEvents*>(this);
    else if (id == IID_IAIMPUIDrawEvents)
        *object = static_cast<IAIMPUIDrawEvents*>(this);
    else if (id == IID_IAIMPUIMouseEvents)
        *object = static_cast<IAIMPUIMouseEvents*>(this);
    else if (id == IID_IAIMPUIMouseWheelEvents)
        *object = static_cast<IAIMPUIMouseWheelEvents*>(this);
    else if (id == IID_IAIMPUIKeyboardEvents)
        *object = static_cast<IAIMPUIKeyboardEvents*>(this);
    return *object ? S_OK : E_NOINTERFACE;
}

IAIMPString* HomeWindow::MakeString(const std::wstring& text)
{
    IAIMPString* value = nullptr;
    if (FAILED(core_->CreateObject(IID_IAIMPString, (void**)&value)) || !value)
        return nullptr;
    value->SetData(const_cast<TChar*>(text.c_str()), (int)text.size());
    return value;
}

void HomeWindow::Log(const char* what, HRESULT result)
{
    std::ofstream file(dir_ + L"\\ui.log", std::ios::app);
    file << what << " failed: 0x" << std::hex << (unsigned)result << "\n";
}

bool HomeWindow::Install(IAIMPCore* core, IAIMPServicePlayer* player, const std::wstring& dataDir)
{
    core_ = core;
    player_ = player;
    dir_ = dataDir;
    core->QueryInterface(IID_IAIMPServiceMessageDispatcher, (void**)&dispatcher_);
    core->QueryInterface(IID_IAIMPServicePlaylistManager, (void**)&playlists_);
    core->QueryInterface(IID_IMidnightApp, (void**)&app_);
    IAIMPServiceMenuManager* menus = nullptr;
    if (FAILED(core->QueryInterface(IID_IAIMPServiceUI, (void**)&ui_)) || !playlists_ ||
        FAILED(core->QueryInterface(IID_IAIMPServiceMenuManager, (void**)&menus)))
        return false;

    IAIMPMenuItem* parent = nullptr;
    HRESULT result = menus->GetBuiltIn(AIMP_MENUID_PLAYER_MAIN_FUNCTIONS, &parent);
    if (FAILED(result)) {
        Log("GetBuiltIn", result);
        menus->Release();
        return false;
    }
    result = core->CreateObject(IID_IAIMPMenuItem, (void**)&menu_);
    if (SUCCEEDED(result)) {
        IAIMPString* id = MakeString(kMenuId);
        IAIMPString* caption = MakeString(L"Midnight");
        menu_->SetValueAsObject(AIMP_MENUITEM_PROPID_ID, id);
        menu_->SetValueAsObject(AIMP_MENUITEM_PROPID_CAPTION, caption);
        menu_->SetValueAsObject(AIMP_MENUITEM_PROPID_PARENT, parent);
        menu_->SetValueAsObject(AIMP_MENUITEM_PROPID_EVENT, static_cast<IAIMPActionEvent*>(this));
        result = core->RegisterExtension(IID_IAIMPServiceMenuManager, menu_);
        if (id) id->Release();
        if (caption) caption->Release();
    }
    if (FAILED(result))
        Log("menu item", result);
    parent->Release();
    menus->Release();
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
    return SUCCEEDED(result);
}

bool HomeWindow::QuestionOpen()
{
    return form_ && form_->HasHandle() && !IsWindowEnabled(form_->GetHandle());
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
    for (IAIMPPlaylistItem* item : queuedCopies_)
        item->Release();
    queuedCopies_.clear();
    if (g_djWindow == this)
        g_djWindow = nullptr;
    if (menu_ && core_) {
        core_->UnregisterExtension(menu_);
        menu_->Release();
        menu_ = nullptr;
    }
    if (ui_) {
        ui_->Release();
        ui_ = nullptr;
    }
    if (dispatcher_) {
        dispatcher_->Release();
        dispatcher_ = nullptr;
    }
    if (playlists_) {
        playlists_->Release();
        playlists_ = nullptr;
    }
    presence_.reset();  // clears the Discord status
    view_.ReleaseArt();  // the cached covers, shadows and fonts are GDI+ objects: free them before GDI+ shuts down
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
    std::wstring command = L"python sync.py";
    STARTUPINFOW startup{sizeof(startup)};
    PROCESS_INFORMATION process{};
    if (CreateProcessW(nullptr, &command[0], nullptr, nullptr, FALSE, CREATE_NO_WINDOW | BELOW_NORMAL_PRIORITY_CLASS, nullptr, engine.c_str(), &startup, &process)) {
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
    std::wstring command = L"python phone_sync.py";
    STARTUPINFOW startup{sizeof(startup)};
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = childInput;
    startup.hStdOutput = childOutput;
    PROCESS_INFORMATION process{};
    if (CreateProcessW(nullptr, &command[0], nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, engine.c_str(), &startup, &process)) {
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
            if (same == lists.end())
                lists.push_back({from.name, L"user", {}});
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
    std::wstring command = L"python dj.py --prewarm";
    STARTUPINFOW startup{sizeof(startup)};
    PROCESS_INFORMATION process{};
    if (CreateProcessW(nullptr, &command[0], nullptr, nullptr, FALSE, CREATE_NO_WINDOW | DETACHED_PROCESS | BELOW_NORMAL_PRIORITY_CLASS, nullptr, engine.c_str(), &startup, &process)) {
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
    std::wstring command = L"python dj.py --release";
    STARTUPINFOW startup{sizeof(startup)};
    PROCESS_INFORMATION process{};
    if (CreateProcessW(nullptr, &command[0], nullptr, nullptr, FALSE, CREATE_NO_WINDOW | DETACHED_PROCESS | BELOW_NORMAL_PRIORITY_CLASS,
                       nullptr, engine.c_str(), &startup, &process)) {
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
    if (CreateProcessW(nullptr, &command[0], nullptr, nullptr, FALSE, CREATE_NO_WINDOW | DETACHED_PROCESS | BELOW_NORMAL_PRIORITY_CLASS, nullptr, engine.c_str(), &startup, &process)) {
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
                } else if (app_ && t.artist.empty() && t.album.empty() && t.title == TrackFromPath(t.path).title) {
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
    view_.SetLibrary(std::move(library));
    RefreshImportedTags();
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
    if (!form_)
        return;
    form_->SetValueAsInt32(AIMPUI_CONTROL_PROPID_VISIBLE, 1);
    if (form_->HasHandle()) {
        HWND hwnd = form_->GetHandle();
        if (hwnd && IsWindow(hwnd)) {
            if (IsIconic(hwnd))
                ShowWindow(hwnd, SW_RESTORE);
            else if (!IsWindowVisible(hwnd))
                ShowWindow(hwnd, SW_SHOW);
            SetWindowPos(hwnd, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
            BringWindowToTop(hwnd);
            SetForegroundWindow(hwnd);
        }
    }
    form_->SetFocus();
}

void HomeWindow::OpenMiniPlayer()
{
    if (miniPlayer_ || !form_ || !form_->HasHandle())
        return;
    HWND main = form_->GetHandle();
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
    form_->SetValueAsInt32(AIMPUI_CONTROL_PROPID_VISIBLE, 0);
    ShowWindow(main, SW_HIDE);
    ShowWindow(miniPlayer_, SW_SHOW);
}

void HomeWindow::CloseMiniPlayer(bool restore)
{
    if (!miniPlayer_)
        return;
    DestroyWindow(miniPlayer_);
    UnregisterClassW(kMiniPlayerClass, GetModuleHandleW(nullptr));
    if (restore) {
        if (form_ && form_->HasHandle())
            ShowWindow(form_->GetHandle(), SW_SHOW);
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
        self->view_.PaintMiniPlayer(dc, mouse);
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

void HomeWindow::MinimizeAimpMainWindow()
{
    if (!dispatcher_ || quitting_)
        return;
    BOOL tray = TRUE;
    dispatcher_->Send(AIMP_MSG_PROPERTY_MINIMIZED_TO_TRAY, AIMP_MSG_PROPVALUE_SET, &tray);
    HWND mainHwnd = nullptr;
    if (SUCCEEDED(dispatcher_->Send(AIMP_MSG_PROPERTY_HWND, AIMP_MPH_MAINFORM, &mainHwnd)) &&
        mainHwnd && IsWindow(mainHwnd)) {
        HWND formHwnd = (form_ && form_->HasHandle()) ? form_->GetHandle() : nullptr;
        if (mainHwnd != formHwnd && IsWindowVisible(mainHwnd) && !IsIconic(mainHwnd))
            ShowWindow(mainHwnd, SW_MINIMIZE);
    }
}

void HomeWindow::Open()
{
    if (!ui_)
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

    IAIMPString* formName = MakeString(L"MidnightHome");
    IAIMPUIForm* form = nullptr;
    HRESULT result = ui_->CreateForm(nullptr, 0, formName, static_cast<IAIMPUIFormEvents*>(this), &form);
    if (formName)
        formName->Release();
    if (FAILED(result) || !form) {
        Log("CreateForm", result);
        CloseOpenMutex();
        open_ = false;
        return;
    }
    form_ = form;

    IAIMPString* caption = MakeString(L"Midnight");
    form->SetValueAsObject(AIMPUI_FORM_PROPID_CAPTION, caption);
    if (caption)
        caption->Release();
    form->SetValueAsInt32(AIMPUI_FORM_PROPID_CLOSEBYESCAPE, 0);
    form->SetValueAsInt32(AIMPUI_FORM_PROPID_SHOWONTASKBAR, 1);

    RECT work{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    int width = std::min<int>(kFormWidth, work.right - work.left), height = std::min<int>(kFormHeight, work.bottom - work.top);
    int left = (work.left + work.right - width) / 2, top = (work.top + work.bottom - height) / 2;
    TAIMPUIControlPlacement placement{};
    placement.Alignment = ualNone;
    placement.Bounds = RECT{left, top, left + width, top + height};
    form->SetPlacement(placement);

    IAIMPString* paintName = MakeString(L"Canvas");
    result = ui_->CreateControl(form, form, paintName, static_cast<IAIMPUIDrawEvents*>(this), IID_IAIMPUIPaintBox, (void**)&paint_);
    if (paintName)
        paintName->Release();
    if (SUCCEEDED(result) && paint_) {
        TAIMPUIControlPlacement fill{};
        fill.Alignment = ualClient;
        fill.Bounds = RECT{0, 0, 0, 0};
        paint_->SetPlacement(fill);
    } else {
        Log("CreateControl(PaintBox)", result);
    }

    if (!paint_) {
        Teardown(true);
        return;
    }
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
    // Shown without blocking; if the host will not show a modeless form, fall back to a modal window.
    form->SetValueAsInt32(AIMPUI_CONTROL_PROPID_VISIBLE, 1);
    if (!form->HasHandle() || !IsWindowVisible(form->GetHandle())) {
        form->ShowModal();
        Teardown(true);
        return;
    }
    FocusForm();
}

void WINAPI HomeWindow::OnCloseQuery(IAIMPUIForm*, BOOL* canClose)
{
    *canClose = TRUE;
    if (!quitting_ && dispatcher_) {
        quitting_ = true;
        HRESULT result = dispatcher_->Send(AIMP_MSG_CMD_QUIT, 0, nullptr);
        if (FAILED(result))
            Log("quit Midnight", result);
    }
}

void HomeWindow::CloseOpenMutex()
{
    if (openMutex_)
        CloseHandle(openMutex_);
    openMutex_ = nullptr;
}

void HomeWindow::Teardown(bool release)
{
    CloseMiniPlayer(false);
    CloseOpenMutex();
    UninstallFormDropTarget();
    StopPhoneSync();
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
    if (release && smartPlaylist_)
        smartPlaylist_->Release();
    smartPlaylist_ = nullptr;
    view_.ClearSleepTimer();
    if (release && paint_)
        paint_->Release();
    paint_ = nullptr;
    if (release && form_)
        form_->Release(FALSE);
    form_ = nullptr;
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
    IAIMPPropertyList* props = nullptr;
    if (FAILED(player_->QueryInterface(IID_IAIMPPropertyList, (void**)&props)) || !props)
        return;
    std::wstring current = GetPropString(props, AIMP_PLAYER_PROPID_OUTPUT);
    std::vector<std::wstring> list;
    IAIMPObjectList* objList = nullptr;
    if (SUCCEEDED(props->GetValueAsObject(AIMP_PLAYER_PROPID_OUTPUT, IID_IAIMPObjectList, (void**)&objList)) && objList) {
        int count = objList->GetCount();
        list.reserve(std::max(0, count));
        for (int i = 0; i < count; ++i) {
            IAIMPString* item = nullptr;
            if (SUCCEEDED(objList->GetObject(i, IID_IAIMPString, (void**)&item)) && item) {
                const TChar* data = item->GetData();
                int len = item->GetLength();
                if (data && len > 0)
                    list.emplace_back(data, len);
                item->Release();
            }
        }
        objList->Release();
    }
    props->Release();

    if (!dir_.empty() && (!outputsLogged_ || current != loggedCurrentOutput_ || list != loggedOutputs_) &&
        (!current.empty() || !list.empty())) {
        outputsLogged_ = true;
        loggedCurrentOutput_ = current;
        loggedOutputs_ = list;
        std::ofstream file(dir_ + L"\\ui.log", std::ios::app);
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

TrackItem HomeWindow::TrackFromPlaylistItem(IAIMPPlaylistItem* item) const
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
    IAIMPFileInfo* info = nullptr;
    if (SUCCEEDED(item->GetValueAsObject(AIMP_PLAYLISTITEM_PROPID_FILEINFO, IID_IAIMPFileInfo, (void**)&info)) && info) {
        std::wstring t = GetPropString(info, AIMP_FILEINFO_PROPID_TITLE);
        std::wstring a = GetPropString(info, AIMP_FILEINFO_PROPID_ARTIST);
        std::wstring al = GetPropString(info, AIMP_FILEINFO_PROPID_ALBUM);
        if (!t.empty())
            out.title = t;
        if (!a.empty())
            out.artist = a;
        if (!al.empty())
            out.album = al;
        info->Release();
    }
    return out;
}

IAIMPPlaylist* HomeWindow::ActiveOrPlayingPlaylist(int* outPlayingIndex) const
{
    if (outPlayingIndex)
        *outPlayingIndex = -1;
    if (player_) {
        IAIMPPlaylistItem* curItem = nullptr;
        if (SUCCEEDED(player_->GetPlaylistItem(&curItem)) && curItem) {
            IAIMPPlaylist* pl = nullptr;
            int idx = -1;
            curItem->GetValueAsInt32(AIMP_PLAYLISTITEM_PROPID_INDEX, &idx);
            HRESULT hr = curItem->GetValueAsObject(AIMP_PLAYLISTITEM_PROPID_PLAYLIST, IID_IAIMPPlaylist, (void**)&pl);
            curItem->Release();
            if (SUCCEEDED(hr) && pl) {
                if (outPlayingIndex)
                    *outPlayingIndex = idx;
                return pl;
            }
        }
    }
    if (!playlists_)
        return nullptr;
    IAIMPPlaylist* pl = nullptr;
    if (FAILED(playlists_->GetPlayingPlaylist(&pl)) || !pl) {
        if (FAILED(playlists_->GetActivePlaylist(&pl)) || !pl)
            return nullptr;
    }
    if (outPlayingIndex) {
        IAIMPPropertyList* props = nullptr;
        if (SUCCEEDED(pl->QueryInterface(IID_IAIMPPropertyList, (void**)&props)) && props) {
            int idx = -1;
            if (SUCCEEDED(props->GetValueAsInt32(AIMP_PLAYLIST_PROPID_PLAYINGINDEX, &idx)))
                *outPlayingIndex = idx;
            props->Release();
        }
    }
    return pl;
}

// The songs in the queue, for comparing only: the queue holds the references.
std::vector<IAIMPPlaylistItem*> HomeWindow::QueuedItems() const
{
    std::vector<IAIMPPlaylistItem*> items;
    IAIMPPlaylistQueue* queue = nullptr;
    if (!playlists_ || FAILED(playlists_->QueryInterface(IID_IAIMPPlaylistQueue, (void**)&queue)) || !queue)
        return items;
    for (int i = 0; i < queue->GetItemCount(); ++i) {
        IAIMPPlaylistItem* item = nullptr;
        if (SUCCEEDED(queue->GetItem(i, IID_IAIMPPlaylistItem, (void**)&item)) && item) {
            items.push_back(item);
            item->Release();
        }
    }
    queue->Release();
    return items;
}

// Where the songs under "Next from" are in the playlist: from `first` on, without the queued ones.
std::vector<int> HomeWindow::UnqueuedFrom(IAIMPPlaylist* playlist, int first) const
{
    std::vector<int> places;
    std::vector<IAIMPPlaylistItem*> queued = QueuedItems();
    for (int i = first; i < playlist->GetItemCount(); ++i) {
        IAIMPPlaylistItem* item = nullptr;
        if (SUCCEEDED(playlist->GetItem(i, IID_IAIMPPlaylistItem, (void**)&item)) && item) {
            if (std::find(queued.begin(), queued.end(), item) == queued.end())
                places.push_back(i);
            item->Release();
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

    if (playlists_) {
        IAIMPPlaylistQueue* queue = nullptr;
        if (SUCCEEDED(playlists_->QueryInterface(IID_IAIMPPlaylistQueue, (void**)&queue)) && queue) {
            int count = queue->GetItemCount();
            for (int i = 0; i < count; ++i) {
                IAIMPPlaylistItem* item = nullptr;
                if (SUCCEEDED(queue->GetItem(i, IID_IAIMPPlaylistItem, (void**)&item)) && item) {
                    TrackItem tr = TrackFromPlaylistItem(item);
                    if (!tr.path.empty() || !tr.title.empty()) {
                        bool rec = IsSmartRecommendedPath(tr.path);
                        nextInQueue.push_back({std::move(tr), rec});
                    }
                    item->Release();
                }
            }
            queue->Release();
        }
    }

    int playingIdx = -1;
    IAIMPPlaylist* pl = ActiveOrPlayingPlaylist(&playingIdx);
    if (pl) {
        IAIMPPropertyList* props = nullptr;
        if (SUCCEEDED(pl->QueryInterface(IID_IAIMPPropertyList, (void**)&props)) && props) {
            listName = GetPropString(props, AIMP_PLAYLIST_PROPID_NAME);
            props->Release();
        }
        if (!listName.empty()) {
            for (int i = 0; i < (int)view_.library.lists.size(); ++i) {
                if (view_.library.lists[i].name == listName) {
                    view_.SetPlayingListIndex(i);
                    break;
                }
            }
        }
        for (int i : UnqueuedFrom(pl, playingIdx + 1)) {
            IAIMPPlaylistItem* item = nullptr;
            if (SUCCEEDED(pl->GetItem(i, IID_IAIMPPlaylistItem, (void**)&item)) && item) {
                TrackItem tr = TrackFromPlaylistItem(item);
                bool rec = IsSmartRecommendedPath(tr.path);
                nextFromList.push_back({std::move(tr), rec});
                item->Release();
            }
        }
        pl->Release();
    }

    view_.SetQueue(listName, std::move(nextInQueue), std::move(nextFromList));
}

void HomeWindow::ApplySmartShuffle(int listIndex, IAIMPPlaylist* wanted)
{
    smartShuffle_ = true;
    int target = listIndex;
    if (target < 0 || target >= (int)view_.library.lists.size())
        target = view_.LibraryListIndex();
    if (target >= 0 && target < (int)view_.library.lists.size())
        view_.RefreshSmartPicks(target);

    if (!playlists_ || !core_)
        return;
    int curIdx = -1;
    IAIMPPlaylist* pl = ActiveOrPlayingPlaylist(&curIdx);
    if (wanted && pl != wanted) {  // a list about to be played: the player is still in the one before
        if (pl)
            pl->Release();
        pl = wanted;
        pl->AddRef();
        curIdx = -1;
    }
    if (!pl)
        return;
    int total = pl->GetItemCount();
    if (total <= 0) {
        pl->Release();
        return;
    }
    pl->AddRef();
    if (smartPlaylist_)
        smartPlaylist_->Release();
    smartPlaylist_ = pl;

    std::vector<IAIMPPlaylistItem*> queued = QueuedItems();
    std::vector<std::wstring> allPaths;  // empty for a queued song, which stays where it is
    allPaths.reserve(total);
    bool firstTime = smartBasePaths_.empty();
    for (int i = 0; i < total; ++i) {
        IAIMPPlaylistItem* item = nullptr;
        if (SUCCEEDED(pl->GetItem(i, IID_IAIMPPlaylistItem, (void**)&item)) && item) {
            std::wstring path = PlaylistItemPath(item);
            if (firstTime && !path.empty() && !IsSmartRecommendedPath(path) &&
                std::find(queuedCopies_.begin(), queuedCopies_.end(), item) == queuedCopies_.end())
                smartBasePaths_.push_back(path);
            allPaths.push_back(std::find(queued.begin(), queued.end(), item) == queued.end() ? path : std::wstring());
            item->Release();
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
            pl->Delete2(i);
    }

    IAIMPObjectList* addList = nullptr;
    if (SUCCEEDED(core_->CreateObject(IID_IAIMPObjectList, (void**)&addList)) && addList) {
        for (const std::wstring& path : rebuilt) {
            IAIMPString* s = MakeString(path);
            if (s) {
                addList->Add(static_cast<IUnknown*>(s));
                s->Release();
            }
        }
        pl->AddList(addList, AIMP_PLAYLIST_ADD_FLAGS_NOTHREADING, -1);
        addList->Release();
    }
    pl->Release();
}

void HomeWindow::RestoreSmartShuffle()
{
    bool hadAdded = !smartAddedPaths_.empty() || !smartBasePaths_.empty();
    smartShuffle_ = false;
    if (!hadAdded || !playlists_ || !core_) {
        smartAddedPaths_.clear();
        smartBasePaths_.clear();
        return;
    }
    int curIdx = -1;
    IAIMPPlaylist* pl = ActiveOrPlayingPlaylist(&curIdx);
    if (smartPlaylist_) {  // something else may be playing by now
        if (pl != smartPlaylist_)
            curIdx = -1;
        if (pl)
            pl->Release();
        pl = smartPlaylist_;
        smartPlaylist_ = nullptr;
    }
    if (pl) {
        int total = pl->GetItemCount();
        int prefixEnd = (curIdx >= 0 && curIdx < total) ? curIdx + 1 : 0;
        if (!smartBasePaths_.empty()) {
            std::vector<int> rest = UnqueuedFrom(pl, prefixEnd);
            for (auto place = rest.rbegin(); place != rest.rend(); ++place)
                pl->Delete2(*place);
            std::vector<std::wstring> kept;  // the songs up to the playing one, and the queued ones that are in the list anyway
            for (int i = 0; i < pl->GetItemCount(); ++i) {
                IAIMPPlaylistItem* item = nullptr;
                if (SUCCEEDED(pl->GetItem(i, IID_IAIMPPlaylistItem, (void**)&item)) && item) {
                    if (i < prefixEnd || std::find(queuedCopies_.begin(), queuedCopies_.end(), item) == queuedCopies_.end())
                        kept.push_back(PlaylistItemPath(item));
                    item->Release();
                }
            }
            auto isKept = [&](const std::wstring& p) {  // each kept song counts once: a list can hold a song twice
                auto same = std::find_if(kept.begin(), kept.end(), [&](const std::wstring& k) { return EqualsPathIgnoreCase(k, p); });
                if (same == kept.end())
                    return false;
                kept.erase(same);
                return true;
            };
            IAIMPObjectList* addList = nullptr;
            if (SUCCEEDED(core_->CreateObject(IID_IAIMPObjectList, (void**)&addList)) && addList) {
                for (const std::wstring& bp : smartBasePaths_) {
                    if (isKept(bp))
                        continue;
                    IAIMPString* s = MakeString(bp);
                    if (s) {
                        addList->Add(static_cast<IUnknown*>(s));
                        s->Release();
                    }
                }
                pl->AddList(addList, AIMP_PLAYLIST_ADD_FLAGS_NOTHREADING, -1);
                addList->Release();
            }
        } else {
            for (int i = total - 1; i >= prefixEnd; --i) {
                IAIMPPlaylistItem* item = nullptr;
                if (SUCCEEDED(pl->GetItem(i, IID_IAIMPPlaylistItem, (void**)&item)) && item) {
                    std::wstring p = PlaylistItemPath(item);
                    item->Release();
                    if (IsSmartRecommendedPath(p))
                        pl->Delete2(i);
                }
            }
        }
        pl->Release();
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
        player_->GetVolume(&cur);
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
    np.state = player_->GetState();
    float vol = 1.0f;
    if (duck_.active()) {
        vol = duck_.saved();
    } else if (SUCCEEDED(player_->GetVolume(&vol))) {
        vol = std::max(0.0f, std::min(1.0f, vol));
    } else {
        vol = view_.now_playing().volume;
    }
    np.volume = vol;

    BOOL shuffle = FALSE;
    if (dispatcher_ && SUCCEEDED(dispatcher_->Send(AIMP_MSG_PROPERTY_SHUFFLE, AIMP_MSG_PROPVALUE_GET, &shuffle))) {
        if (dj_.enabled && shuffle != FALSE && !restoringShuffle_ && !forcingShuffleOff_) {
            BOOL off = FALSE;
            forcingShuffleOff_ = true;
            dispatcher_->Send(AIMP_MSG_PROPERTY_SHUFFLE, AIMP_MSG_PROPVALUE_SET, &off);
            forcingShuffleOff_ = false;
            shuffle = FALSE;
        }
        if (dj_.enabled) {
            np.shuffle = false;
            np.shuffleMode = ShuffleMode::Off;
        } else if (shuffle != FALSE) {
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
    } else {
        np.shuffle = dj_.enabled ? false : (smartShuffle_ || view_.now_playing().shuffle);
        np.shuffleMode = dj_.enabled ? ShuffleMode::Off
                                     : (smartShuffle_ ? ShuffleMode::Smart : view_.now_playing().shuffleMode);
    }

    BOOL repeat = FALSE;
    if (dispatcher_ && SUCCEEDED(dispatcher_->Send(AIMP_MSG_PROPERTY_REPEAT, AIMP_MSG_PROPVALUE_GET, &repeat)))
        np.repeat = (repeat != FALSE);
    else
        np.repeat = view_.now_playing().repeat;

    std::wstring album;
    if (np.state != AIMP_PLAYER_STATE_STOPPED) {
        IAIMPFileInfo* info = nullptr;
        if (SUCCEEDED(player_->GetInfo(&info)) && info) {
            album = GetPropString(info, AIMP_FILEINFO_PROPID_ALBUM);
            np.path = GetPropString(info, AIMP_FILEINFO_PROPID_FILENAME);
            if (np.path.empty())
                np.path = GetPropString(info, AIMP_FILEINFO_PROPID_URL);
            np.title = GetPropString(info, AIMP_FILEINFO_PROPID_TITLE);
            np.artist = GetPropString(info, AIMP_FILEINFO_PROPID_ARTIST);
            double infoDur = 0.0;
            if (SUCCEEDED(info->GetValueAsFloat(AIMP_FILEINFO_PROPID_DURATION, &infoDur)) && std::isfinite(infoDur) && infoDur > 0.0)
                np.duration = infoDur;
            info->Release();
        }
        double dur = 0.0;
        if (SUCCEEDED(player_->GetDuration(&dur)) && std::isfinite(dur) && dur > 0.0)
            np.duration = dur;
        double pos = 0.0;
        if (SUCCEEDED(player_->GetPosition(&pos)) && std::isfinite(pos) && pos >= 0.0)
            np.position = pos;
    }

    SettingsState st = view_.settings();
    BOOL crossfade = FALSE;
    if (dispatcher_ && SUCCEEDED(dispatcher_->Send(AIMP_MSG_PROPERTY_CROSSMIXING, AIMP_MSG_PROPVALUE_GET, &crossfade)))
        st.crossfade = (crossfade != FALSE);
    BOOL equalizer = FALSE;
    if (dispatcher_ && SUCCEEDED(dispatcher_->Send(AIMP_MSG_PROPERTY_EQUALIZER, AIMP_MSG_PROPVALUE_GET, &equalizer)))
        st.equalizer = (equalizer != FALSE);
    st.animations = View::animations_enabled;
    if (app_)
        app_->ReadSettings(st);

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
    track.playing = np.state == AIMP_PLAYER_STATE_PLAYING;
    track.dj = dj_.enabled;
    track.coverUrl = presenceCover_;
    presence_->Update(track);
}

void HomeWindow::AutoOpen()
{
    if (GetFileAttributesW((dir_ + L"\\no_autostart").c_str()) != INVALID_FILE_ATTRIBUTES)
        return;
    Open();
    if (open_) {
        MinimizeAimpMainWindow();
        FocusForm();
    }
}

void HomeWindow::Repaint()
{
    if (miniPlayer_)
        InvalidateRect(miniPlayer_, nullptr, FALSE);
    else if (paint_)
        paint_->Invalidate();
}

void WINAPI HomeWindow::OnDraw(IUnknown*, HCANVAS canvas, const RECT r)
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
        std::ofstream file(dir_ + L"\\ui.log", std::ios::app);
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
    if (action.type == Action::OpenMiniPlayer) {
        OpenMiniPlayer();
        return;
    }
    if (action.type == Action::RestoreMainWindow) {
        CloseMiniPlayer(true);
        return;
    }
    if (action.type == Action::SelectOutput) {
        if (player_ && !action.path.empty()) {
            IAIMPPropertyList* props = nullptr;
            if (SUCCEEDED(player_->QueryInterface(IID_IAIMPPropertyList, (void**)&props)) && props) {
                IAIMPString* value = MakeString(action.path);
                if (value) {
                    HRESULT hr = props->SetValueAsObject(AIMP_PLAYER_PROPID_OUTPUT, value);
                    if (FAILED(hr))
                        Log("set output", hr);
                    value->Release();
                }
                props->Release();
            }
        }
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
    if (action.type == Action::SetLyricsOffset) {
        if (!dir_.empty() && !SaveLyricsOffsetsFile(dir_ + L"\\lyrics_offsets.tsv", view_.lyrics_offsets()))
            Log("SaveLyricsOffsetsFile", HRESULT_FROM_WIN32(GetLastError()));
        return;
    }
    if (action.type == Action::ChangeProfilePicture) {
        if (dir_.empty())
            return;
        HWND owner = (form_ && form_->HasHandle()) ? form_->GetHandle() : nullptr;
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
        if (dispatcher_) {
            LongWord prop = action.type == Action::ToggleCrossfade ? AIMP_MSG_PROPERTY_CROSSMIXING : AIMP_MSG_PROPERTY_EQUALIZER;
            BOOL val = (action.type == Action::ToggleCrossfade ? view_.settings().crossfade : view_.settings().equalizer) ? TRUE : FALSE;
            HRESULT hr = dispatcher_->Send(prop, AIMP_MSG_PROPVALUE_SET, &val);
            if (FAILED(hr))
                Log(action.type == Action::ToggleCrossfade ? "set crossfade" : "set equalizer", hr);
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
        HWND owner = (form_ && form_->HasHandle()) ? form_->GetHandle() : nullptr;
        auto picked = PickFileDialogPaths(owner, L"Choose music folder", nullptr, nullptr, false, true);
        if (!picked.empty() && AppendMusicDir(picked[0])) {
            StartEngineSync();
            Repaint();
        }
        return;
    }
    if (action.type == Action::AddSongs) {
        HWND owner = (form_ && form_->HasHandle()) ? form_->GetHandle() : nullptr;
        auto picked = PickFileDialogPaths(
            owner, L"Add songs", L"Audio files",
            L"*.mp3;*.flac;*.m4a;*.wav;*.ogg;*.opus;*.aac;*.wma;*.alac;*.aiff;*.ape;*.wv", true, false);
        if (!picked.empty())
            ImportMediaPaths(picked, action.list);
        return;
    }
    if (action.type == Action::AddSongsFolder) {
        HWND owner = (form_ && form_->HasHandle()) ? form_->GetHandle() : nullptr;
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
    if (action.type == Action::ChangeSound) {
        if (app_) {
            app_->ApplySettings(view_.settings());
            SyncPlayer();
        }
        Repaint();
        return;
    }
    if (action.type == Action::OpenAimpSettings) {
        if (dispatcher_) {
            HRESULT hr = dispatcher_->Send(AIMP_MSG_CMD_OPTIONS, 0, nullptr);
            if (FAILED(hr))
                Log("open options", hr);
        }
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
        HWND owner = (form_ && form_->HasHandle()) ? form_->GetHandle() : nullptr;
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
        HWND owner = (form_ && form_->HasHandle()) ? form_->GetHandle() : nullptr;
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
        if (action.list == 0 && playlists_ && player_) {
            IAIMPPlaylistQueue* queue = nullptr;
            if (SUCCEEDED(playlists_->QueryInterface(IID_IAIMPPlaylistQueue, (void**)&queue)) && queue) {
                IAIMPPlaylistItem* item = nullptr;
                if (SUCCEEDED(queue->GetItem(action.track, IID_IAIMPPlaylistItem, (void**)&item)) && item) {
                    player_->Play2(item);  // while it is queued, so the list carries on from where it was
                    queue->Delete(item);
                    item->Release();
                }
                queue->Release();
            }
        } else if (action.list == 1 && player_) {
            int curIdx = -1;
            IAIMPPlaylist* pl = ActiveOrPlayingPlaylist(&curIdx);
            if (pl) {
                std::vector<int> places = UnqueuedFrom(pl, curIdx + 1);
                IAIMPPlaylistItem* item = nullptr;
                if (action.track >= 0 && action.track < (int)places.size() &&
                    SUCCEEDED(pl->GetItem(places[action.track], IID_IAIMPPlaylistItem, (void**)&item)) && item) {
                    player_->Play2(item);
                    item->Release();
                }
                pl->Release();
            }
        }
        manualTrackChange_ = false;
        SyncQueue();
        SyncPlayer();
        Repaint();
        return;
    }
    if (action.type == Action::QueueRemove) {
        if (action.list == 0 && playlists_) {
            IAIMPPlaylistQueue* queue = nullptr;
            if (SUCCEEDED(playlists_->QueryInterface(IID_IAIMPPlaylistQueue, (void**)&queue)) && queue) {
                IAIMPPlaylistItem* item = nullptr;
                if (SUCCEEDED(queue->GetItem(action.track, IID_IAIMPPlaylistItem, (void**)&item)) && item) {
                    Unqueue(queue, item);
                    item->Release();
                }
                queue->Release();
            }
        } else if (action.list == 1) {
            int curIdx = -1;
            IAIMPPlaylist* pl = ActiveOrPlayingPlaylist(&curIdx);
            if (pl) {
                std::vector<int> places = UnqueuedFrom(pl, curIdx + 1);
                if (action.track >= 0 && action.track < (int)places.size())
                    pl->Delete2(places[action.track]);
                pl->Release();
            }
        }
        SyncQueue();
        Repaint();
        return;
    }
    if (action.type == Action::QueueClear) {
        if (playlists_) {
            IAIMPPlaylistQueue* queue = nullptr;
            if (SUCCEEDED(playlists_->QueryInterface(IID_IAIMPPlaylistQueue, (void**)&queue)) && queue) {
                for (int i = queue->GetItemCount() - 1; i >= 0; --i) {
                    IAIMPPlaylistItem* item = nullptr;
                    if (SUCCEEDED(queue->GetItem(i, IID_IAIMPPlaylistItem, (void**)&item)) && item) {
                        Unqueue(queue, item);
                        item->Release();
                    }
                }
                queue->Release();
            }
        }
        SyncQueue();
        Repaint();
        return;
    }
    if (action.type == Action::QueueReorder) {
        if (action.list == 0 && playlists_) {
            IAIMPPlaylistQueue* queue = nullptr;
            if (SUCCEEDED(playlists_->QueryInterface(IID_IAIMPPlaylistQueue, (void**)&queue)) && queue) {
                queue->Move2(action.track, action.sourceList);
                queue->Release();
            }
        } else if (action.list == 1 && core_) {
            int curIdx = -1;
            IAIMPPlaylist* pl = ActiveOrPlayingPlaylist(&curIdx);
            if (pl) {
                std::vector<int> places = UnqueuedFrom(pl, curIdx + 1);
                int from = action.track, to = action.sourceList, count = (int)places.size();
                IAIMPPlaylistItem* item = nullptr;
                if (from >= 0 && to >= 0 && from < count && to < count && from != to &&
                    SUCCEEDED(pl->GetItem(places[from], IID_IAIMPPlaylistItem, (void**)&item)) && item) {
                    IAIMPString* path = MakeString(PlaylistItemPath(item));
                    item->Release();
                    if (path) {
                        // Without the moved song everything behind it is one place up, so this place is right both ways
                        pl->Delete2(places[from]);
                        pl->Add(static_cast<IUnknown*>(path), AIMP_PLAYLIST_ADD_FLAGS_NOTHREADING,
                                places[to] < pl->GetItemCount() ? places[to] : -1);
                        path->Release();
                    }
                }
                pl->Release();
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
        if (dispatcher_) {
            if (action.type == Action::Previous || action.type == Action::Next)
                manualTrackChange_ = true;
            LongWord cmd = action.type == Action::Previous ? AIMP_MSG_CMD_PREV
                           : action.type == Action::Next   ? AIMP_MSG_CMD_NEXT
                                                           : AIMP_MSG_CMD_PLAYPAUSE;
            HRESULT hr = dispatcher_->Send(cmd, 0, nullptr);
            if (FAILED(hr))
                Log("player command", hr);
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
            if (dispatcher_) {
                BOOL value = TRUE;
                HRESULT hr = dispatcher_->Send(AIMP_MSG_PROPERTY_SHUFFLE, AIMP_MSG_PROPVALUE_SET, &value);
                if (FAILED(hr))
                    Log("set shuffle", hr);
            }
        } else if (mode == ShuffleMode::Smart) {
            if (dispatcher_) {
                BOOL off = FALSE;
                forcingShuffleOff_ = true;
                dispatcher_->Send(AIMP_MSG_PROPERTY_SHUFFLE, AIMP_MSG_PROPVALUE_SET, &off);
                forcingShuffleOff_ = false;
            }
            int target = (view_.playing_list_index() >= 0)
                             ? view_.playing_list_index()
                             : (view_.current_list() >= 0 ? view_.current_list() : view_.LibraryListIndex());
            ApplySmartShuffle(target);
        } else {
            RestoreSmartShuffle();
            if (dispatcher_) {
                BOOL off = FALSE;
                HRESULT hr = dispatcher_->Send(AIMP_MSG_PROPERTY_SHUFFLE, AIMP_MSG_PROPVALUE_SET, &off);
                if (FAILED(hr))
                    Log("set shuffle", hr);
            }
        }
        SyncPlayer();
        SyncQueue();
        Repaint();
        return;
    }
    if (action.type == Action::ToggleRepeat) {
        if (dispatcher_) {
            BOOL value = view_.now_playing().repeat ? TRUE : FALSE;
            HRESULT hr = dispatcher_->Send(AIMP_MSG_PROPERTY_REPEAT, AIMP_MSG_PROPVALUE_SET, &value);
            if (FAILED(hr))
                Log("set repeat", hr);
        }
        SyncPlayer();
        return;
    }
    if (action.type == Action::Seek) {
        if (player_) {
            HRESULT hr = player_->SetPosition(action.position);
            if (FAILED(hr))
                Log("SetPosition", hr);
        }
        return;
    }
    if (action.type == Action::SetVolume) {
        if (player_) {
            float v = std::max(0.0f, std::min(1.0f, action.volume));
            volumeFading_ = false;
            sleepPauseAfterFade_ = false;
            fadeDuration_ = kFadeSeconds;
            float ducked = 0.0f;
            HRESULT hr = duck_.Update(v, &ducked) ? player_->SetVolume(ducked) : player_->SetVolume(v);
            if (FAILED(hr))
                Log("SetVolume", hr);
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
    if (action.type == Action::PlayTrack && (action.track < 0 || action.track >= (int)list->tracks.size()))
        return;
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
    view_.SetPlayingListIndex(action.list);
    smartBasePaths_.clear();
    smartAddedPaths_.clear();
    IAIMPPlaylist* playlist = PreparePlaylist(*list);
    if (!playlist)
        return;
    manualTrackChange_ = true;
    HRESULT result = E_FAIL;
    if (action.type == Action::PlayTrack) {
        IAIMPPlaylistItem* item = nullptr;
        if (SUCCEEDED(playlist->GetItem(action.track, IID_IAIMPPlaylistItem, (void**)&item)) && item) {
            result = player_->Play2(item);
            item->Release();
        }
        if (FAILED(result))
            Log("Play2", result);
        if (smartShuffle_ && list->kind != L"dj")
            ApplySmartShuffle(action.list, playlist);
    } else {
        if (smartShuffle_ && list->kind != L"dj")
            ApplySmartShuffle(action.list, playlist);
        result = PlayFromTop(playlist);
        if (FAILED(result))
            Log("play list", result);
    }
    manualTrackChange_ = false;
    playlist->Release();
    SyncQueue();
    Repaint();
}

void HomeWindow::QueueTrack(const std::wstring& path, bool playNext)
{
    if (path.empty() || !playlists_ || !core_)
        return;
    IAIMPPlaylist* playlist = nullptr;
    if (FAILED(playlists_->GetPlayingPlaylist(&playlist)) || !playlist) {
        if (FAILED(playlists_->GetActivePlaylist(&playlist)) || !playlist) {
            if (FAILED(playlists_->CreatePlaylist(nullptr, TRUE, &playlist)) || !playlist)
                return;
        }
    }
    int insertIn = -1;
    if (playNext) {
        IAIMPPropertyList* props = nullptr;
        if (SUCCEEDED(playlist->QueryInterface(IID_IAIMPPropertyList, (void**)&props)) && props) {
            int playingIndex = -1;
            if (SUCCEEDED(props->GetValueAsInt32(AIMP_PLAYLIST_PROPID_PLAYINGINDEX, &playingIndex)) && playingIndex >= 0)
                insertIn = playingIndex + 1;
            props->Release();
        }
    }
    Enqueue(playlist, path, insertIn, playNext);
    playlist->Release();
}

void HomeWindow::Enqueue(IAIMPPlaylist* playlist, const std::wstring& path, int insertIn, bool first)
{
    std::vector<IAIMPPlaylistItem*> queued = QueuedItems();
    for (size_t i = queuedCopies_.size(); i-- > 0;) {  // the ones that have been played are ordinary songs now
        if (std::find(queued.begin(), queued.end(), queuedCopies_[i]) == queued.end()) {
            queuedCopies_[i]->Release();
            queuedCopies_.erase(queuedCopies_.begin() + i);
        }
    }
    int countBefore = playlist->GetItemCount();
    IAIMPString* fileUri = MakeString(path);
    if (!fileUri)
        return;
    HRESULT addHr = playlist->Add(static_cast<IUnknown*>(fileUri), AIMP_PLAYLIST_ADD_FLAGS_NOTHREADING, insertIn);
    fileUri->Release();
    if (FAILED(addHr)) {
        Log("Playlist::Add", addHr);
        return;
    }
    int countAfter = playlist->GetItemCount();
    int addedIndex = (insertIn >= 0 && insertIn < countAfter) ? insertIn : (countAfter - 1);
    IAIMPPlaylistQueue* queue = nullptr;
    if (countAfter <= countBefore || FAILED(playlists_->QueryInterface(IID_IAIMPPlaylistQueue, (void**)&queue)) || !queue)
        return;
    IAIMPPlaylistItem* item = nullptr;
    if (SUCCEEDED(playlist->GetItem(addedIndex, IID_IAIMPPlaylistItem, (void**)&item)) && item) {
        queue->Add(item, first ? TRUE : FALSE);
        queuedCopies_.push_back(item);
    }
    queue->Release();
}

// Takes a song out of the queue, and out of its playlist too when it was only put there to be queued.
void HomeWindow::Unqueue(IAIMPPlaylistQueue* queue, IAIMPPlaylistItem* item)
{
    queue->Delete(item);
    auto copy = std::find(queuedCopies_.begin(), queuedCopies_.end(), item);
    if (copy == queuedCopies_.end())
        return;
    queuedCopies_.erase(copy);
    IAIMPPlaylist* playlist = nullptr;
    if (SUCCEEDED(item->GetValueAsObject(AIMP_PLAYLISTITEM_PROPID_PLAYLIST, IID_IAIMPPlaylist, (void**)&playlist)) && playlist) {
        playlist->Delete(item);
        playlist->Release();
    }
    item->Release();
}

// The open playlist Midnight made for a list, if any. In AIMP the user can have one with the same name: that one is theirs.
IAIMPPlaylist* HomeWindow::FindOwnPlaylist(IAIMPString* name) const
{
    IAIMPPlaylist* playlist = nullptr;
    if (app_)
        return SUCCEEDED(playlists_->GetLoadedPlaylistByName(name, &playlist)) ? playlist : nullptr;
    std::string made = "\n" + ReadFileBytes(dir_ + L"\\aimp_playlists.txt");
    std::wstring wanted(name->GetData(), name->GetLength());
    for (int i = 0; i < playlists_->GetLoadedPlaylistCount(); ++i) {
        IAIMPPropertyList* props = nullptr;
        if (FAILED(playlists_->GetLoadedPlaylist(i, &playlist)) || !playlist)
            continue;
        bool own = false;
        if (SUCCEEDED(playlist->QueryInterface(IID_IAIMPPropertyList, (void**)&props)) && props) {
            std::string id = Utf8(GetPropString(props, AIMP_PLAYLIST_PROPID_ID));
            own = !id.empty() && GetPropString(props, AIMP_PLAYLIST_PROPID_NAME) == wanted && made.find("\n" + id + "\n") != std::string::npos;
            props->Release();
        }
        if (own)
            return playlist;
        playlist->Release();
    }
    return nullptr;
}

IAIMPPlaylist* HomeWindow::CreateOwnPlaylist(IAIMPString* name)
{
    IAIMPPlaylist* playlist = nullptr;
    HRESULT created = playlists_->CreatePlaylist(name, TRUE, &playlist);
    if (FAILED(created) || !playlist) {
        Log("CreatePlaylist", created);
        return nullptr;
    }
    IAIMPPropertyList* props = nullptr;
    if (!app_ && SUCCEEDED(playlist->QueryInterface(IID_IAIMPPropertyList, (void**)&props)) && props) {
        std::ofstream(dir_ + L"\\aimp_playlists.txt", std::ios::binary | std::ios::app)
            << Utf8(GetPropString(props, AIMP_PLAYLIST_PROPID_ID)) << "\n";
        props->Release();
    }
    return playlist;
}

// The playlist AIMP shows for a list: reused (and refilled) when one with the same name is open, so tabs do not pile up.
IAIMPPlaylist* HomeWindow::PreparePlaylist(const PlaylistItem& list)
{
    IAIMPString* name = MakeString(list.name);
    if (!name)
        return nullptr;
    struct Queued { int place; std::wstring path; bool copy; };
    std::vector<Queued> queued;  // emptying the playlist takes its songs out of the queue: they go back below
    IAIMPPlaylist* playlist = FindOwnPlaylist(name);
    if (playlist) {
        std::vector<IAIMPPlaylistItem*> all = QueuedItems();
        for (int place = 0; place < (int)all.size(); ++place) {
            IAIMPPlaylistItem* item = all[place];
            IAIMPPlaylist* owner = nullptr;
            if (SUCCEEDED(item->GetValueAsObject(AIMP_PLAYLISTITEM_PROPID_PLAYLIST, IID_IAIMPPlaylist, (void**)&owner)) && owner) {
                if (owner == playlist)
                    queued.push_back({place, PlaylistItemPath(item),
                                      std::find(queuedCopies_.begin(), queuedCopies_.end(), item) != queuedCopies_.end()});
                owner->Release();
            }
        }
        playlist->DeleteAll();
    } else {
        playlist = CreateOwnPlaylist(name);
    }
    name->Release();
    if (!playlist)
        return nullptr;

    IAIMPObjectList* items = nullptr;
    if (SUCCEEDED(core_->CreateObject(IID_IAIMPObjectList, (void**)&items)) && items) {
        for (const TrackItem& track : list.tracks) {
            IAIMPString* path = MakeString(track.path);
            if (path) {
                items->Add(static_cast<IUnknown*>(path));
                path->Release();
            }
        }
        playlist->AddList(items, AIMP_PLAYLIST_ADD_FLAGS_NOTHREADING, -1);
        items->Release();
    }
    IAIMPPlaylistQueue* queue = nullptr;
    if (!queued.empty() && SUCCEEDED(playlists_->QueryInterface(IID_IAIMPPlaylistQueue, (void**)&queue)) && queue) {
        for (const Queued& song : queued) {
            int before = queue->GetItemCount();
            for (int i = 0; !song.copy && i < playlist->GetItemCount() && queue->GetItemCount() == before; ++i) {
                IAIMPPlaylistItem* item = nullptr;
                if (SUCCEEDED(playlist->GetItem(i, IID_IAIMPPlaylistItem, (void**)&item)) && item) {
                    if (EqualsPathIgnoreCase(PlaylistItemPath(item), song.path))
                        queue->Add(item, FALSE);
                    item->Release();
                }
            }
            if (queue->GetItemCount() == before)
                Enqueue(playlist, song.path, -1, false);
            if (queue->GetItemCount() > before && song.place < before)
                queue->Move2(before, song.place);
        }
        queue->Release();
    }
    playlists_->SetActivePlaylist(playlist);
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

    if (playlists_ && core_) {
        const PlaylistItem& target = view_.library.lists[targetListIndex];
        IAIMPString* nameStr = MakeString(target.name);
        IAIMPPlaylist* pl = nullptr;
        if (nameStr) {
            pl = FindOwnPlaylist(nameStr);
            if (!pl)
                pl = CreateOwnPlaylist(nameStr);
            nameStr->Release();
        }
        if (pl) {
            auto appendPathsToPlaylist = [&](const std::vector<std::wstring>& paths) {
                IAIMPObjectList* listObj = nullptr;
                if (FAILED(core_->CreateObject(IID_IAIMPObjectList, (void**)&listObj)) || !listObj)
                    return;
                for (const std::wstring& path : paths) {
                    IAIMPString* s = MakeString(path);
                    if (s) {
                        listObj->Add(static_cast<IUnknown*>(s));
                        s->Release();
                    }
                }
                if (listObj->GetCount() > 0)
                    pl->AddList(listObj, AIMP_PLAYLIST_ADD_FLAGS_NOTHREADING, -1);
                listObj->Release();
            };

            std::set<std::wstring> existingInPl;
            int count0 = pl->GetItemCount();
            for (int i = 0; i < count0; ++i) {
                IAIMPPlaylistItem* item = nullptr;
                if (SUCCEEDED(pl->GetItem(i, IID_IAIMPPlaylistItem, (void**)&item)) && item) {
                    existingInPl.insert(MusicPathKey(PlaylistItemPath(item)));
                    item->Release();
                }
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
                appendPathsToPlaylist(seed);
            }

            std::vector<std::wstring> toAdd;
            for (const std::wstring& path : audioFiles)
                if (existingInPl.insert(MusicPathKey(path)).second)
                    toAdd.push_back(path);

            int beforeAdd = pl->GetItemCount();
            appendPathsToPlaylist(toAdd);
            int afterAdd = pl->GetItemCount();
            playlists_->SetActivePlaylist(pl);

            auto readPlaylistTrack = [](IAIMPPlaylistItem* item, const std::wstring& fallbackPath) -> TrackItem {
                std::wstring itemPath = PlaylistItemPath(item);
                TrackItem tr = TrackFromPath(!itemPath.empty() ? itemPath : fallbackPath);
                IAIMPFileInfo* info = nullptr;
                if (item && SUCCEEDED(item->GetValueAsObject(AIMP_PLAYLISTITEM_PROPID_FILEINFO, IID_IAIMPFileInfo, (void**)&info)) && info) {
                    std::wstring t = GetPropString(info, AIMP_FILEINFO_PROPID_TITLE);
                    if (!t.empty())
                        tr.title = t;
                    tr.artist = GetPropString(info, AIMP_FILEINFO_PROPID_ARTIST);
                    tr.album = GetPropString(info, AIMP_FILEINFO_PROPID_ALBUM);
                    tr.genre = GetPropString(info, AIMP_FILEINFO_PROPID_GENRE);
                    int bpm = 0;
                    if (SUCCEEDED(info->GetValueAsInt32(AIMP_FILEINFO_PROPID_BPM, &bpm)))
                        tr.bpm = bpm;
                    double dur = 0.0;
                    if (SUCCEEDED(info->GetValueAsFloat(AIMP_FILEINFO_PROPID_DURATION, &dur)) && std::isfinite(dur) && dur > 0.0)
                        tr.duration = (int)std::lround(dur);
                    info->Release();
                }
                return tr;
            };

            for (int i = beforeAdd; i < afterAdd; ++i) {
                IAIMPPlaylistItem* item = nullptr;
                if (SUCCEEDED(pl->GetItem(i, IID_IAIMPPlaylistItem, (void**)&item)) && item) {
                    std::wstring fb = (i - beforeAdd < (int)toAdd.size()) ? toAdd[i - beforeAdd] : L"";
                    imported.push_back(readPlaylistTrack(item, fb));
                    item->Release();
                }
            }
            // Also match any requested files that were already inside the AIMP playlist
            std::set<std::wstring> importedPaths;
            for (const auto& track : imported)
                importedPaths.insert(MusicPathKey(track.path));
            for (const std::wstring& path : audioFiles)
                if (importedPaths.insert(MusicPathKey(path)).second)
                    imported.push_back(TrackFromPath(path));
            pl->Release();
        }
    }
    if (imported.empty()) {
        for (const std::wstring& path : audioFiles)
            imported.push_back(TrackFromPath(path));
    }

    int newlyAdded = view_.AddTracksToPlaylist(targetListIndex, imported);
    if (newlyAdded > 0 && isUser && app_) {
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
    if (!app_ || importedTagPaths_.empty())
        return;
    std::unordered_map<std::wstring, TrackItem> ready;
    for (auto it = importedTagPaths_.begin(); it != importedTagPaths_.end();) {
        TrackItem tags;
        if (app_->ReadTrackInfo(*it, tags)) {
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
        SavePlaylists();
        Repaint();
    }
}

void HomeWindow::InstallFormDropTarget()
{
    if (!form_ || !form_->HasHandle())
        return;
    HWND hwnd = form_->GetHandle();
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
    // At 125% or 150% display scaling AIMP reports mouse positions in unscaled units while the canvas it gives
    // OnDraw is in real pixels (no scale on it): scale the position up so a click lands where it was aimed
    if (loggedDpi_ > 0 && loggedDpi_ != 96) {
        x = MulDiv(x, loggedDpi_, 96);
        y = MulDiv(y, loggedDpi_, 96);
    }
}

void HomeWindow::LogClick(int x, int y)
{
    // The first few clicks after a scale change go to ui.log with the real cursor position, to confirm the mapping
    if (clicksLogged_ >= 3 || dir_.empty() || !form_ || !form_->HasHandle())
        return;
    ++clicksLogged_;
    POINT cursor{};
    GetCursorPos(&cursor);
    ScreenToClient(form_->GetHandle(), &cursor);
    int cx = x, cy = y;
    ToCanvas(cx, cy);
    std::ofstream file(dir_ + L"\\ui.log", std::ios::app);
    file << "click from AIMP " << x << "," << y << " -> canvas " << cx << "," << cy << "; cursor in window " << cursor.x
         << "," << cursor.y << " (dpi " << loggedDpi_ << ")\n";
}

void WINAPI HomeWindow::OnMouseDoubleClick(IUnknown*, TAIMPUIMouseButton button, int x, int y, WORD)
{
    ToCanvas(x, y);
    if (button != umbLeft)
        return;
    Action action;
    bool repaint = view_.DoubleClick(x, y, &action);
    if (action.type != Action::None)
        Perform(action);
    if (repaint)
        Repaint();
}

void WINAPI HomeWindow::OnMouseDown(IUnknown*, TAIMPUIMouseButton button, int x, int y, WORD)
{
    LogClick(x, y);
    ToCanvas(x, y);
    if (button == umbRight) {
        if (view_.RightClick(x, y))
            Repaint();
        return;
    }
    if (button != umbLeft)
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

void WINAPI HomeWindow::OnMouseMove(IUnknown*, int x, int y, WORD)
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

void WINAPI HomeWindow::OnMouseLeave(IUnknown*)
{
    if (!view_.dragging() && view_.MouseMove(-1, -1))
        Repaint();
}

void WINAPI HomeWindow::OnMouseUp(IUnknown*, TAIMPUIMouseButton button, int x, int y, WORD)
{
    ToCanvas(x, y);
    if (button != umbLeft)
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

BOOL WINAPI HomeWindow::OnMouseWheel(IUnknown*, int delta, int, int, WORD)
{
    if (view_.Wheel(delta))
        Repaint();
    return TRUE;
}

// Typing goes to the form, because the search box is drawn by the view and has no native control of its own.
void WINAPI HomeWindow::OnKeyPress(IUnknown*, WCHAR* key)
{
    if (!key)
        return;
    if (view_.renaming()) {
        Action action;
        bool repaint = view_.TypeRenameChar(*key, &action);
        if (action.type != Action::None)
            Perform(action);
        if (repaint)
            Repaint();
        return;
    }
    if (view_.library_search_open()) {
        if (view_.TypeLibraryChar(*key))
            Repaint();
        return;
    }
    if (!view_.search_focused()) {
        Action action;
        if ((*key == L'q' || *key == L'Q') && view_.QueueSong(&action))
            Perform(action);
        return;
    }
    std::wstring query = view_.query();
    if (*key == L'\b') {
        if (query.empty())
            return;
        query.pop_back();
    } else if (*key >= 32) {
        query.push_back(*key);
    } else {
        return;
    }
    view_.SetQuery(query);
    Repaint();
}

void WINAPI HomeWindow::OnKeyDown(IUnknown*, WORD* key, WORD modifiers)
{
    // Ctrl+V pastes, Ctrl+A or Delete clears the box; Escape/Return go to the view.
    if (!key)
        return;
    if (*key == VK_ESCAPE || *key == VK_RETURN) {
        Action action;
        bool repaint = view_.KeyDown(*key, &action);
        if (action.type != Action::None)
            Perform(action);
        if (repaint)
            Repaint();
        return;
    }
    if (*key == VK_DELETE || ((modifiers & AIMPUI_FLAGS_MOD_CTRL) && *key == 'A')) {
        if (view_.renaming()) {
            Action action;
            if (view_.RenameClear(&action))
                Repaint();
        } else if (view_.library_search_open()) {
            if (view_.ClearLibrarySearch())
                Repaint();
        } else if (view_.search_focused()) {
            view_.SetQuery(L"");
            Repaint();
        }
    } else if ((modifiers & AIMPUI_FLAGS_MOD_CTRL) && *key == 'V' && OpenClipboard(nullptr)) {
        if (HANDLE data = GetClipboardData(CF_UNICODETEXT)) {
            if (const wchar_t* text = static_cast<const wchar_t*>(GlobalLock(data))) {
                std::wstring pasted(text);
                GlobalUnlock(data);
                pasted.erase(std::remove_if(pasted.begin(), pasted.end(), [](wchar_t c) { return c < 32; }), pasted.end());
                if (view_.renaming()) {
                    if (view_.RenamePaste(pasted))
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
        IAIMPFileInfo* info = nullptr;
        if (SUCCEEDED(player_->GetInfo(&info)) && info) {
            std::wstring p = GetPropString(info, AIMP_FILEINFO_PROPID_FILENAME);
            if (p.empty())
                p = GetPropString(info, AIMP_FILEINFO_PROPID_URL);
            info->Release();
            if (!p.empty())
                return p;
        }
        IAIMPPlaylistItem* item = nullptr;
        if (SUCCEEDED(player_->GetPlaylistItem(&item)) && item) {
            std::wstring p = PlaylistItemPath(item);
            item->Release();
            if (!p.empty())
                return p;
        }
    }
    return {};
}

bool HomeWindow::IsRepeatEnabled() const
{
    BOOL repeat = FALSE;
    if (dispatcher_ && SUCCEEDED(dispatcher_->Send(AIMP_MSG_PROPERTY_REPEAT, AIMP_MSG_PROPVALUE_GET, &repeat)))
        return repeat != FALSE;
    return view_.now_playing().repeat;
}

std::wstring HomeWindow::ResolveNextSongPath(const std::wstring& currentPath) const
{
    bool repeat = IsRepeatEnabled();
    IAIMPPlaylist* playlist = nullptr;
    int currentIndex = -1;
    if (player_) {
        IAIMPPlaylistItem* item = nullptr;
        if (SUCCEEDED(player_->GetPlaylistItem(&item)) && item) {
            item->GetValueAsInt32(AIMP_PLAYLISTITEM_PROPID_INDEX, &currentIndex);
            item->GetValueAsObject(AIMP_PLAYLISTITEM_PROPID_PLAYLIST, IID_IAIMPPlaylist, (void**)&playlist);
            item->Release();
        }
    }
    if (!playlist && playlists_)
        playlists_->GetPlayingPlaylist(&playlist);
    if (playlist) {
        if (currentIndex < 0) {
            IAIMPPropertyList* props = nullptr;
            if (SUCCEEDED(playlist->QueryInterface(IID_IAIMPPropertyList, (void**)&props)) && props) {
                props->GetValueAsInt32(AIMP_PLAYLIST_PROPID_PLAYINGINDEX, &currentIndex);
                props->Release();
            }
        }
        int count = playlist->GetItemCount();
        int nextIdx = (currentIndex >= 0 && currentIndex + 1 < count) ? (currentIndex + 1)
                    : (repeat && currentIndex >= 0 && currentIndex + 1 == count && count > 0) ? 0
                    : -1;
        if (nextIdx >= 0) {
            IAIMPPlaylistItem* nextItem = nullptr;
            if (SUCCEEDED(playlist->GetItem(nextIdx, IID_IAIMPPlaylistItem, (void**)&nextItem)) && nextItem) {
                std::wstring nextPath = PlaylistItemPath(nextItem);
                nextItem->Release();
                if (!nextPath.empty()) {
                    playlist->Release();
                    return nextPath;
                }
            }
        }
        std::vector<std::wstring> paths;
        paths.reserve(count);
        for (int i = 0; i < count; ++i) {
            IAIMPPlaylistItem* pi = nullptr;
            if (SUCCEEDED(playlist->GetItem(i, IID_IAIMPPlaylistItem, (void**)&pi)) && pi) {
                paths.push_back(PlaylistItemPath(pi));
                pi->Release();
            }
        }
        playlist->Release();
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
    auto checkPlaylist = [&](IAIMPPlaylist* playlist) -> int {
        if (!playlist)
            return -1;
        IAIMPPropertyList* props = nullptr;
        if (FAILED(playlist->QueryInterface(IID_IAIMPPropertyList, (void**)&props)) || !props)
            return -1;
        std::wstring id = GetPropString(props, AIMP_PLAYLIST_PROPID_ID);
        std::wstring name = GetPropString(props, AIMP_PLAYLIST_PROPID_NAME);
        props->Release();
        if (!djPlaylistId_.empty() && !id.empty())
            return EqualsPathIgnoreCase(id, djPlaylistId_) ? 1 : 0;
        if (!name.empty())
            return EqualsPathIgnoreCase(name, L"DJ") ? 1 : 0;
        return -1;
    };

    if (player_) {
        IAIMPPlaylistItem* item = nullptr;
        if (SUCCEEDED(player_->GetPlaylistItem(&item)) && item) {
            std::wstring itemPath = PlaylistItemPath(item);
            IAIMPPlaylist* itemPl = nullptr;
            item->GetValueAsObject(AIMP_PLAYLISTITEM_PROPID_PLAYLIST, IID_IAIMPPlaylist, (void**)&itemPl);
            item->Release();
            if (itemPl) {
                bool sameTrack = itemPath.empty() || path.empty() || EqualsPathIgnoreCase(itemPath, path);
                int match = sameTrack ? checkPlaylist(itemPl) : -1;
                itemPl->Release();
                if (match >= 0)
                    return match == 1;
            }
        }
    }
    if (playlists_) {
        IAIMPPlaylist* playingPl = nullptr;
        if (SUCCEEDED(playlists_->GetPlayingPlaylist(&playingPl)) && playingPl) {
            int match = checkPlaylist(playingPl);
            playingPl->Release();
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
    std::wstring command = L"python lyrics.py --song \"" + path + L"\"";
    STARTUPINFOW startup{sizeof(startup)};
    PROCESS_INFORMATION process{};
    if (CreateProcessW(nullptr, &command[0], nullptr, nullptr, FALSE, CREATE_NO_WINDOW | DETACHED_PROCESS | BELOW_NORMAL_PRIORITY_CLASS,
                       nullptr, engine.c_str(), &startup, &process)) {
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
        if (player_ && player_->GetState() != AIMP_PLAYER_STATE_PLAYING)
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
    if ((flags & AIMP_MES_END_OF_PLAYLIST) && !(flags & AIMP_MES_HAS_NEXT_TRACK) &&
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
    float current = 0.0f;
    if (SUCCEEDED(player_->GetVolume(&current))) {
        float ducked = 0.0f;
        if (duck_.Begin(current, &ducked))
            player_->SetVolume(ducked);
    }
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
    float current = restore * kDuckLevel;
    player_->GetVolume(&current);
    fadeFrom_ = current;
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
            if (player_->GetState() == AIMP_PLAYER_STATE_PLAYING)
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
        bool wavOk = wav_ && wav_->Start(line.audio);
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
    if (!CreateProcessW(nullptr, &command[0], nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, engine.c_str(), &startup, &process))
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
    if (dispatcher_) {
        startingDjPlayback_ = true;
        HRESULT hr = dispatcher_->Send(AIMP_MSG_CMD_NEXT, 0, nullptr);
        startingDjPlayback_ = false;
        if (FAILED(hr))
            Log("player command", hr);
    }
    if (resumeOnStart && player_ && player_->GetState() == AIMP_PLAYER_STATE_PAUSED)
        player_->Resume();
}

void HomeWindow::StartPendingDjPlayback()
{
    CloseDjProcess(introProcessOwned_);
    pausedForIntro_ = false;
    if (!pendingDjPlaylist_ || !player_) {
        if (pendingDjPlaylist_) {
            pendingDjPlaylist_->Release();
            pendingDjPlaylist_ = nullptr;
        }
        return;
    }
    IAIMPPlaylist* playlist = pendingDjPlaylist_;
    pendingDjPlaylist_ = nullptr;
    startingDjPlayback_ = true;
    HRESULT result = PlayFromTop(playlist);
    startingDjPlayback_ = false;
    if (FAILED(result))
        Log("play DJ list", result);
    playlist->Release();
}

// Starts the first song of the list. Play3 resumes wherever AIMP last was in that playlist, which made the DJ announce
// the first song and then play another one.
HRESULT HomeWindow::PlayFromTop(IAIMPPlaylist* playlist)
{
    if (!player_ || !playlist)
        return E_POINTER;
    IAIMPPlaylistItem* first = nullptr;
    if (playlist->GetItemCount() > 0 && SUCCEEDED(playlist->GetItem(0, IID_IAIMPPlaylistItem, (void**)&first)) && first) {
        HRESULT result = player_->Play2(first);
        first->Release();
        if (SUCCEEDED(result))
            return result;
    }
    return player_->Play3(playlist);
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
    if (pendingDjPlaylist_) {
        pendingDjPlaylist_->Release();
        pendingDjPlaylist_ = nullptr;
    }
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
    if (!dispatcher_)
        return;
    BOOL current = FALSE;
    bool got = SUCCEEDED(dispatcher_->Send(AIMP_MSG_PROPERTY_SHUFFLE, AIMP_MSG_PROPVALUE_GET, &current));
    if (!hasSavedShuffle_ && got) {
        savedShuffle_ = (current != FALSE);
        hasSavedShuffle_ = true;
    }
    if (!got || current != FALSE) {
        BOOL off = FALSE;
        forcingShuffleOff_ = true;
        dispatcher_->Send(AIMP_MSG_PROPERTY_SHUFFLE, AIMP_MSG_PROPVALUE_SET, &off);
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
    if (dispatcher_) {
        restoringShuffle_ = true;
        BOOL val = restore ? TRUE : FALSE;
        dispatcher_->Send(AIMP_MSG_PROPERTY_SHUFFLE, AIMP_MSG_PROPVALUE_SET, &val);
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
        if (pendingDjPlaylist_) {
            IAIMPPropertyList* props = nullptr;
            if (SUCCEEDED(pendingDjPlaylist_->QueryInterface(IID_IAIMPPropertyList, (void**)&props)) && props) {
                djPlaylistId_ = GetPropString(props, AIMP_PLAYLIST_PROPID_ID);
                props->Release();
            }
        }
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

    if (!pausedForIntro_ && player_ && player_->GetState() == AIMP_PLAYER_STATE_PLAYING) {
        if (SUCCEEDED(player_->Pause()))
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
    HWND window = app_ && form_ && form_->HasHandle() ? form_->GetHandle() : nullptr;
    const ULONGLONG tick = GetTickCount64();
    const double seconds = spectrumTick_ ? std::clamp((tick - spectrumTick_) / 1000.0, 0.001, 0.2) : 1.0 / 30;
    spectrumTick_ = tick;
    bool live = window && !IsIconic(window) && view_.SetSpectrum(app_->Spectrum(), seconds);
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
    int frames = app_->Waveform(sound, 576);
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
                               view_.now_playing().state != AIMP_PLAYER_STATE_STOPPED &&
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
