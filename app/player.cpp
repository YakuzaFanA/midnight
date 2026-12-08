#include "ui_text.h"
#include "player.h"

#include <propkey.h>
#include <propsys.h>
#include <propvarutil.h>
#include <shobjidl.h>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <sstream>

namespace {

const wchar_t kOutputPrefix[] = L"WASAPI: ";
const wchar_t kDefaultOutput[] = L"Windows Default";

std::wstring Key(std::wstring path)
{
    CharLowerBuffW(&path[0], (DWORD)path.size());
    return path;
}

struct String : Object<IAIMPString> {
    std::wstring value;
    bool Is(REFIID id) const override { return id == IID_IAIMPString; }
    TChar* WINAPI GetData() override { return &value[0]; }
    int WINAPI GetLength() override { return (int)value.size(); }
    HRESULT WINAPI SetData(TChar* chars, int count) override
    {
        value.assign(chars ? chars : L"", chars && count > 0 ? (size_t)count : 0);
        return S_OK;
    }
    int WINAPI GetHashCode() override { return 0; }
    NOT_USED(HRESULT WINAPI GetChar(int, TChar*))
    NOT_USED(HRESULT WINAPI SetChar(int, TChar))
    NOT_USED(HRESULT WINAPI Add(IAIMPString*))
    NOT_USED(HRESULT WINAPI Add2(TChar*, int))
    NOT_USED(HRESULT WINAPI ChangeCase(int))
    NOT_USED(HRESULT WINAPI Clone(IAIMPString**))
    NOT_USED(HRESULT WINAPI Compare(IAIMPString*, int*, BOOL))
    NOT_USED(HRESULT WINAPI Compare2(TChar*, int, int*, BOOL))
    NOT_USED(HRESULT WINAPI Delete(int, int))
    NOT_USED(HRESULT WINAPI Find(IAIMPString*, int*, int, int))
    NOT_USED(HRESULT WINAPI Find2(TChar*, int, int*, int, int))
    NOT_USED(HRESULT WINAPI Insert(int, IAIMPString*))
    NOT_USED(HRESULT WINAPI Insert2(int, TChar*, int))
    NOT_USED(HRESULT WINAPI Replace(IAIMPString*, IAIMPString*, int))
    NOT_USED(HRESULT WINAPI Replace2(TChar*, int, TChar*, int, int))
    NOT_USED(HRESULT WINAPI SubString(int, int, IAIMPString**))
};

struct ObjectList : Object<IAIMPObjectList> {
    std::vector<IUnknown*> items;
    ~ObjectList() override { ObjectList::Clear(); }
    bool Is(REFIID id) const override { return id == IID_IAIMPObjectList; }
    HRESULT WINAPI Add(IUnknown* object) override
    {
        if (!object)
            return E_POINTER;
        object->AddRef();
        items.push_back(object);
        return S_OK;
    }
    HRESULT WINAPI Clear() override
    {
        for (IUnknown* item : items)
            item->Release();
        items.clear();
        return S_OK;
    }
    int WINAPI GetCount() override { return (int)items.size(); }
    HRESULT WINAPI GetObject(int index, REFIID id, void** object) override
    {
        return index >= 0 && index < (int)items.size() ? items[index]->QueryInterface(id, object) : E_INVALIDARG;
    }
    NOT_USED(HRESULT WINAPI Delete(int))
    NOT_USED(HRESULT WINAPI Insert(int, IUnknown*))
    NOT_USED(HRESULT WINAPI SetObject(int, IUnknown*))
};

struct FileInfo : Properties<IAIMPFileInfo> {
    TrackItem track;
    bool Is(REFIID id) const override { return id == IID_IAIMPFileInfo || id == IID_IAIMPPropertyList; }
    HRESULT WINAPI GetValueAsFloat(int id, double* value) override
    {
        if (id != AIMP_FILEINFO_PROPID_DURATION)
            return E_FAIL;
        *value = track.duration;
        return S_OK;
    }
    HRESULT WINAPI GetValueAsInt32(int id, int* value) override
    {
        if (id != AIMP_FILEINFO_PROPID_BPM)
            return E_FAIL;
        *value = track.bpm;
        return S_OK;
    }
    HRESULT WINAPI GetValueAsObject(int id, REFIID iid, void** value) override
    {
        const std::wstring* text = id == AIMP_FILEINFO_PROPID_FILENAME ? &track.path
                                   : id == AIMP_FILEINFO_PROPID_TITLE  ? &track.title
                                   : id == AIMP_FILEINFO_PROPID_ARTIST ? &track.artist
                                   : id == AIMP_FILEINFO_PROPID_ALBUM  ? &track.album
                                   : id == AIMP_FILEINFO_PROPID_GENRE  ? &track.genre
                                                                       : nullptr;
        if (!text || text->empty() || iid != IID_IAIMPString)
            return E_FAIL;
        *value = NewString(*text);
        return S_OK;
    }
    NOT_USED(HRESULT WINAPI Assign(IAIMPFileInfo*))
    NOT_USED(HRESULT WINAPI Clone(IAIMPFileInfo**))
};

// The song's own tags, as Windows reads them. Only fills what is still empty.
void ReadTags(TrackItem& track)
{
    IPropertyStore* store = nullptr;
    if (FAILED(SHGetPropertyStoreFromParsingName(track.path.c_str(), nullptr, GPS_DEFAULT, IID_PPV_ARGS(&store))))
        return;
    auto text = [&](const PROPERTYKEY& key, std::wstring& out) {
        PROPVARIANT value;
        PropVariantInit(&value);
        PWSTR read = nullptr;
        if (out.empty() && SUCCEEDED(store->GetValue(key, &value)) && value.vt != VT_EMPTY &&
            SUCCEEDED(PropVariantToStringAlloc(value, &read))) {
            out = read;
            CoTaskMemFree(read);
        }
        PropVariantClear(&value);
    };
    std::wstring bpm;
    text(PKEY_Title, track.title);
    text(PKEY_Music_Artist, track.artist);
    text(PKEY_Music_AlbumTitle, track.album);
    text(PKEY_Music_Genre, track.genre);
    text(PKEY_Music_BeatsPerMinute, bpm);
    if (track.bpm <= 0)
        track.bpm = _wtoi(bpm.c_str());
    PROPVARIANT length;
    PropVariantInit(&length);
    ULONGLONG ticks = 0;
    if (track.duration <= 0 && SUCCEEDED(store->GetValue(PKEY_Media_Duration, &length)) &&
        SUCCEEDED(PropVariantToUInt64(length, &ticks)))
        track.duration = (int)(ticks / 10000000);
    PropVariantClear(&length);
    store->Release();
}

}  // namespace

IAIMPString* NewString(const std::wstring& text)
{
    auto* string = new String();
    string->value = text;
    return string;
}

IAIMPObjectList* NewObjectList() { return new ObjectList(); }

std::wstring TextOf(IUnknown* object)
{
    IAIMPString* string = nullptr;
    std::wstring out;
    if (object && SUCCEEDED(object->QueryInterface(IID_IAIMPString, (void**)&string)) && string) {
        out.assign(string->GetData(), string->GetLength());
        string->Release();
    }
    return out;
}

// ---------------------------------------------------------------- playlists

HRESULT WINAPI PlaylistEntry::GetValueAsInt32(int id, int* value)
{
    if (id != AIMP_PLAYLISTITEM_PROPID_INDEX)
        return E_FAIL;
    *value = owner ? index : -1;
    return S_OK;
}

HRESULT WINAPI PlaylistEntry::GetValueAsObject(int id, REFIID iid, void** value)
{
    *value = nullptr;
    if (id == AIMP_PLAYLISTITEM_PROPID_FILENAME && iid == IID_IAIMPString) {
        *value = NewString(path);
    } else if (id == AIMP_PLAYLISTITEM_PROPID_PLAYLIST && owner) {
        return owner->QueryInterface(iid, value);
    } else if (id == AIMP_PLAYLISTITEM_PROPID_FILEINFO && iid == IID_IAIMPFileInfo) {
        auto* info = new FileInfo();
        info->track = player->Info(path);
        *value = static_cast<IAIMPFileInfo*>(info);
    }
    return *value ? S_OK : E_FAIL;
}

HRESULT WINAPI Playlist::QueryInterface(REFIID iid, LPVOID* object)
{
    if (iid == IID_IAIMPPropertyList) {
        *object = static_cast<IAIMPPropertyList*>(&props);
        AddRef();
        return S_OK;
    }
    return Object::QueryInterface(iid, object);
}

HRESULT WINAPI Playlist::Props::GetValueAsInt32(int id, int* value)
{
    if (id != AIMP_PLAYLIST_PROPID_PLAYINGINDEX)
        return E_FAIL;
    PlaylistEntry* playing = list->player->current();
    *value = playing && playing->owner == list ? playing->index : -1;
    return S_OK;
}

HRESULT WINAPI Playlist::Props::GetValueAsObject(int id, REFIID iid, void** value)
{
    if (iid != IID_IAIMPString || (id != AIMP_PLAYLIST_PROPID_NAME && id != AIMP_PLAYLIST_PROPID_ID))
        return E_FAIL;
    *value = NewString(id == AIMP_PLAYLIST_PROPID_NAME ? list->name : list->id);
    return S_OK;
}

void Playlist::Reindex()
{
    for (int i = 0; i < (int)items.size(); ++i)
        items[i]->index = i;
}

void Playlist::Insert(const std::wstring& path, int at)
{
    auto* item = new PlaylistEntry();
    item->player = player;
    item->owner = this;
    item->path = path;
    if (at < 0 || at >= (int)items.size()) {
        for (PlaylistEntry* other : items)
            item->order = std::max(item->order, other->order + 1);
        item->index = (int)items.size();
        items.push_back(item);
        return;
    }
    item->order = at > 0 ? items[at - 1]->order : items[at]->order;
    items.insert(items.begin() + at, item);
}

void Playlist::Clear()
{
    for (PlaylistEntry* item : items) {
        item->owner = nullptr;
        item->Release();
    }
    items.clear();
    shuffled = false;
}

void Playlist::Shuffle(PlaylistEntry* first)
{
    std::shuffle(items.begin(), items.end(), player->random_);
    auto found = std::find(items.begin(), items.end(), first);
    if (found != items.end())
        std::iter_swap(items.begin(), found);
    shuffled = true;
    Reindex();
}

void Playlist::Unshuffle()
{
    std::stable_sort(items.begin(), items.end(),
                     [](const PlaylistEntry* a, const PlaylistEntry* b) { return a->order < b->order; });
    shuffled = false;
    Reindex();
}

HRESULT WINAPI Playlist::Add(IUnknown* file, LongWord, int insertIn)
{
    std::wstring path = TextOf(file);
    if (path.empty())
        return E_INVALIDARG;
    Insert(path, insertIn);
    Reindex();
    player->ScheduleRefresh();
    return S_OK;
}

HRESULT WINAPI Playlist::AddList(IAIMPObjectList* list, LongWord, int insertIn)
{
    if (!list)
        return E_POINTER;
    int at = insertIn >= 0 && insertIn < (int)items.size() ? insertIn : -1;
    int order = 0;
    for (PlaylistEntry* item : items)
        order = std::max(order, item->order);
    for (int i = 0; i < list->GetCount(); ++i) {
        IAIMPString* file = nullptr;
        if (FAILED(list->GetObject(i, IID_IAIMPString, (void**)&file)) || !file)
            continue;
        std::wstring path = TextOf(file);
        file->Release();
        if (path.empty())
            continue;
        if (at >= 0) {
            Insert(path, at++);
            continue;
        }
        auto* item = new PlaylistEntry();
        item->player = player;
        item->owner = this;
        item->path = path;
        item->order = ++order;
        items.push_back(item);
    }
    Reindex();
    player->ScheduleRefresh();
    return S_OK;
}

HRESULT WINAPI Playlist::Delete(IAIMPPlaylistItem* item)
{
    auto found = std::find(items.begin(), items.end(), item);
    return found == items.end() ? E_INVALIDARG : Delete2((int)(found - items.begin()));
}

HRESULT WINAPI Playlist::Delete2(int itemIndex)
{
    if (itemIndex < 0 || itemIndex >= (int)items.size())
        return E_INVALIDARG;
    PlaylistEntry* item = items[itemIndex];
    items.erase(items.begin() + itemIndex);
    Reindex();
    item->owner = nullptr;
    player->Delete(item);  // a song that left its playlist is not in the queue either
    item->Release();
    player->ScheduleRefresh();
    return S_OK;
}

HRESULT WINAPI Playlist::DeleteAll()
{
    player->Delete2(this);
    Clear();
    player->ScheduleRefresh();
    return S_OK;
}

HRESULT WINAPI Playlist::GetItem(int index, REFIID iid, void** object)
{
    return index >= 0 && index < (int)items.size() ? items[index]->QueryInterface(iid, object) : E_INVALIDARG;
}

// ---------------------------------------------------------------- player

Player::Player(const std::wstring& dataDir, void (*readTags)(TrackItem&))
    : dir_(dataDir), readTags_(readTags ? readTags : ReadTags)
{
    outputs_.player = this;
    Load();
}

Player::~Player()
{
    Close();
    for (PlaylistEntry* item : queue_)
        item->Release();
    if (next_)
        next_->Release();
    if (current_)
        current_->Release();
    for (Playlist* list : playlists_)
        list->Release();
}

bool Player::Open(HWND window, bool silent)
{
    window_ = window;
    bool ok = audio_.Open(window, kAudioMessage, settings.device, silent);
    ApplySettings();
    return ok;
}

void Player::Close()
{
    {
        std::lock_guard<std::mutex> lock(tagsMutex_);
        stopTags_ = true;
    }
    tagsChanged_.notify_one();
    if (tagWorker_.joinable())
        tagWorker_.join();
    audio_.Close();
}

HRESULT WINAPI Player::QueryInterface(REFIID id, LPVOID* object)
{
    if (id == IID_IUnknown || id == IID_IAIMPServicePlayer)
        *object = static_cast<IAIMPServicePlayer*>(this);
    else if (id == IID_IAIMPServicePlaylistManager)
        *object = static_cast<IAIMPServicePlaylistManager*>(this);
    else if (id == IID_IAIMPPlaylistQueue)
        *object = static_cast<IAIMPPlaylistQueue*>(this);
    else if (id == IID_IAIMPPropertyList)
        *object = static_cast<IAIMPPropertyList*>(&outputs_);
    else
        *object = nullptr;
    return *object ? S_OK : E_NOINTERFACE;
}

void Player::Fire(LongWord message, int param)
{
    if (window_ && audio_.Playing())
        SetTimer(window_, kTickTimer, 500, nullptr);
    else if (window_)
        KillTimer(window_, kTickTimer);
    HRESULT result = S_OK;
    if (hook)
        hook->CoreMessage(message, param, nullptr, &result);
}

TrackItem Player::Info(const std::wstring& path, bool* tagsReady)
{
    // The engine's library has cleaned-up tags; the file's own tags fill the rest
    WIN32_FILE_ATTRIBUTE_DATA file{};
    std::wstring home = dir_ + L"\\home.tsv";
    if (GetFileAttributesExW(home.c_str(), GetFileExInfoStandard, &file) &&
        CompareFileTime(&file.ftLastWriteTime, &libraryTime_) != 0) {
        libraryTime_ = file.ftLastWriteTime;
        info_.clear();
        Library library;
        LoadHomeFile(home, library);
        for (const PlaylistItem& list : library.lists)
            for (const TrackItem& track : list.tracks)
                info_.emplace(Key(track.path), track);
    }
    const auto key = Key(path);
    auto known = info_.find(key);
    TrackItem track = known == info_.end() ? TrackItem{} : known->second;
    track.path = path;
    if (tagsReady)
        *tagsReady = true;
    if (track.album.empty() && !path.empty()) {
        std::lock_guard<std::mutex> lock(tagsMutex_);
        auto [tags, inserted] = fileTags_.try_emplace(key);
        if (inserted && !stopTags_) {
            pendingTags_.push_back(path);
            if (!tagWorker_.joinable())
                tagWorker_ = std::thread(&Player::ReadPendingTags, this, window_);
            tagsChanged_.notify_one();
        }
        const auto& file = tags->second;
        if (tagsReady)
            *tagsReady = !file.path.empty();
        if (track.title.empty()) track.title = file.title;
        if (track.artist.empty()) track.artist = file.artist;
        if (track.album.empty()) track.album = file.album;
        if (track.genre.empty()) track.genre = file.genre;
        if (track.bpm <= 0) track.bpm = file.bpm;
        if (track.duration <= 0) track.duration = file.duration;
    }
    if (track.title.empty())
        track.title = TrackFromPath(path).title;
    return track;
}

void Player::ReadPendingTags(HWND window)
{
    const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    std::unique_lock<std::mutex> lock(tagsMutex_);
    while (true) {
        tagsChanged_.wait(lock, [this] { return stopTags_ || !pendingTags_.empty(); });
        if (stopTags_)
            break;
        TrackItem tags;
        tags.path = std::move(pendingTags_.front());
        pendingTags_.pop_front();
        lock.unlock();
        if (SUCCEEDED(com))
            readTags_(tags);
        const auto key = Key(tags.path);
        lock.lock();
        fileTags_[key] = std::move(tags);
        if (pendingTags_.empty() && !stopTags_ && window)
            PostMessageW(window, kTagsReadyMessage, 0, 0);
    }
    lock.unlock();
    if (SUCCEEDED(com))
        CoUninitialize();
}

void Player::TagsReady()
{
    Fire(AIMP_MSG_EVENT_PLAYING_FILE_INFO);
    Fire(AIMP_MSG_EVENT_PLAYBACK_QUEUE);
}

// ------ what plays next

PlaylistEntry* Player::FindNext() const
{
    if (!queue_.empty())
        return queue_.front();
    Playlist* list = current_ && current_->owner ? current_->owner : playing_;
    if (!list || list->items.empty())
        return nullptr;
    int index = !current_ ? 0 : current_->owner ? current_->index + 1 : current_->index;
    if (index < (int)list->items.size())
        return list->items[index];
    return settings.repeat ? list->items.front() : nullptr;
}

void Player::TakeFromQueue(PlaylistEntry* item)
{
    auto queued = std::find(queue_.begin(), queue_.end(), item);
    if (queued == queue_.end())
        return;
    queue_.erase(queued);
    item->Release();
    // Queued songs sit anywhere in the playlist. Right behind the song before it, the list carries on from there
    if (item->owner && current_ && current_->owner == item->owner && current_ != item) {
        auto& items = item->owner->items;
        items.erase(items.begin() + item->index);
        int after = current_->index > item->index ? current_->index : current_->index + 1;
        items.insert(items.begin() + after, item);
        item->order = current_->order;
        item->owner->Reindex();
    }
}

void Player::ScheduleRefresh()
{
    if (needNext_ && !refreshPosted_ && window_)
        refreshPosted_ = PostMessageW(window_, kRefreshNextMessage, 0, 0) != FALSE;
}

void Player::RefreshNext()
{
    refreshPosted_ = false;
    if (!needNext_)
        return;
    PlaylistEntry* next = FindNext();
    if (next == next_)
        return;
    if (next_)
        next_->Release();
    next_ = next;
    if (next_)
        next_->AddRef();
    audio_.SetNext(next_ ? next_->path : L"");
}

void Player::SetCurrent(PlaylistEntry* item)
{
    item->AddRef();
    TakeFromQueue(item);
    if (current_)
        current_->Release();
    current_ = item;
    if (item->owner)
        playing_ = item->owner;
    if (next_)
        next_->Release();
    next_ = nullptr;
    needNext_ = restored_ = false;
    if (settings.shuffle && playing_ && !playing_->shuffled)
        playing_->Shuffle(item);
}

bool Player::Start(PlaylistEntry* item)
{
    if (streaming_)
        Fire(AIMP_MSG_EVENT_STREAM_END, AIMP_MES_HAS_NEXT_TRACK);
    streaming_ = false;
    SetCurrent(item);
    if (!audio_.Play(item->path))
        return false;
    streaming_ = true;
    Fire(AIMP_MSG_EVENT_STREAM_START);
    Fire(AIMP_MSG_EVENT_PLAYER_STATE, GetState());
    Save();
    return true;
}

void Player::StartOrSkip(PlaylistEntry* item)
{
    // Songs that were moved or deleted are skipped, once round the list at most
    size_t tries = queue_.size() + (item && item->owner ? item->owner->items.size() : 1);
    for (; item && tries > 0; --tries) {
        if (Start(item))
            return;
        item = FindNext();
    }
    Finish();
}

void Player::Finish()
{
    audio_.Stop();
    needNext_ = streaming_ = false;
    Fire(AIMP_MSG_EVENT_STREAM_END, AIMP_MES_END_OF_PLAYLIST | AIMP_MES_END_OF_QUEUE);
    Fire(AIMP_MSG_EVENT_PLAYER_STATE, AIMP_PLAYER_STATE_STOPPED);
}

void Player::OnAudio(WPARAM event, LPARAM serial)
{
    if (event == (WPARAM)AudioEvent::ExclusiveDeviceChanged) {
        audio_.OnExclusiveDeviceChange(serial);
        return;
    }
    if ((LONG)serial != audio_.Serial())
        return;  // about a song that has been replaced since
    if (event == (WPARAM)AudioEvent::NeedNext) {
        needNext_ = true;
        RefreshNext();
    } else if (event == (WPARAM)AudioEvent::Advanced && next_) {
        Fire(AIMP_MSG_EVENT_STREAM_END, AIMP_MES_HAS_NEXT_TRACK);
        SetCurrent(next_);
        Fire(AIMP_MSG_EVENT_STREAM_START);
        Save();
    } else if (event == (WPARAM)AudioEvent::Ended) {
        if (PlaylistEntry* next = FindNext())
            StartOrSkip(next);
        else
            Finish();
    }
}

void Player::Tick()
{
    if (audio_.Playing())
        Fire(AIMP_MSG_EVENT_PLAYER_UPDATE_POSITION);
}

// ------ controls

void Player::Next()
{
    if (PlaylistEntry* next = FindNext())
        StartOrSkip(next);
}

void Player::Previous()
{
    double position = 0;
    GetPosition(&position);
    bool first = !current_ || !current_->owner || current_->index == 0;
    if (first || position > 3.0) {
        SetPosition(0);
        return;
    }
    StartOrSkip(current_->owner->items[current_->index - 1]);
}

void Player::TogglePlay()
{
    int state = GetState();
    if (state == AIMP_PLAYER_STATE_PLAYING)
        Pause();
    else if (state == AIMP_PLAYER_STATE_PAUSED)
        Resume();
    else if (current_)
        StartOrSkip(current_);
    else if (active_ && !active_->items.empty())
        StartOrSkip(active_->items.front());
}

HRESULT WINAPI Player::Play2(IAIMPPlaylistItem* item)
{
    if (!item)
        return E_POINTER;
    auto* entry = static_cast<PlaylistEntry*>(item);
    entry->AddRef();
    bool played = Start(entry);
    entry->Release();
    if (played)
        return S_OK;
    Next();
    return GetState() == AIMP_PLAYER_STATE_STOPPED ? E_FAIL : S_OK;
}

HRESULT WINAPI Player::Play3(IAIMPPlaylist* playlist)
{
    auto* list = static_cast<Playlist*>(playlist);
    return list && !list->items.empty() ? Play2(list->items.front()) : E_INVALIDARG;
}

int WINAPI Player::GetState()
{
    if (audio_.Playing())
        return AIMP_PLAYER_STATE_PLAYING;
    return audio_.Paused() || restored_ ? AIMP_PLAYER_STATE_PAUSED : AIMP_PLAYER_STATE_STOPPED;
}

HRESULT WINAPI Player::Pause()
{
    if (GetState() != AIMP_PLAYER_STATE_PLAYING)
        return E_FAIL;
    audio_.Pause();
    Fire(AIMP_MSG_EVENT_PLAYER_STATE, AIMP_PLAYER_STATE_PAUSED);
    return S_OK;
}

HRESULT WINAPI Player::Resume()
{
    if (restored_) {
        restored_ = false;
        if (!audio_.Play(current_->path, true)) {
            Next();
            return S_OK;
        }
        audio_.SetPosition(restoredPosition_);
        streaming_ = true;
        // "Subtrack": the song counts as heard from here on, not from its beginning
        Fire(AIMP_MSG_EVENT_STREAM_START_SUBTRACK);
    }
    if (!audio_.Paused())
        return E_FAIL;
    audio_.Resume();
    Fire(AIMP_MSG_EVENT_PLAYER_STATE, AIMP_PLAYER_STATE_PLAYING);
    return S_OK;
}

HRESULT WINAPI Player::Stop()
{
    if (GetState() != AIMP_PLAYER_STATE_STOPPED)
        Finish();
    restored_ = false;
    return S_OK;
}

HRESULT WINAPI Player::GetDuration(double* seconds)
{
    *seconds = restored_ ? Info(current_->path).duration : audio_.Duration();
    return S_OK;
}

HRESULT WINAPI Player::GetPosition(double* seconds)
{
    *seconds = restored_ ? restoredPosition_ : audio_.Position();
    return S_OK;
}

HRESULT WINAPI Player::SetPosition(const double seconds)
{
    if (restored_)
        restoredPosition_ = std::max(0.0, seconds);
    else if (!audio_.SetPosition(std::max(0.0, seconds)))
        return E_FAIL;
    Fire(AIMP_MSG_EVENT_PROPERTY_VALUE, AIMP_MSG_PROPERTY_PLAYER_POSITION);
    return S_OK;
}

HRESULT WINAPI Player::SetVolume(const float level)
{
    settings.volume = std::isfinite(level) ? std::max(0.0f, std::min(1.0f, level)) : 1.0f;
    audio_.SetVolume(settings.volume);
    return S_OK;
}

HRESULT WINAPI Player::GetInfo(IAIMPFileInfo** info)
{
    if (!current_ || GetState() == AIMP_PLAYER_STATE_STOPPED)
        return E_FAIL;
    auto* file = new FileInfo();
    file->track = Info(current_->path);
    if (!restored_)
        file->track.duration = (int)std::lround(audio_.Duration());
    *info = file;
    return S_OK;
}

HRESULT WINAPI Player::GetPlaylistItem(IAIMPPlaylistItem** item)
{
    if (!current_)
        return E_FAIL;
    current_->AddRef();
    *item = current_;
    return S_OK;
}

void Player::SetShuffle(bool on)
{
    settings.shuffle = on;
    Playlist* list = current_ && current_->owner ? current_->owner : playing_;
    if (list && on != list->shuffled) {
        if (on)
            list->Shuffle(current_);
        else
            list->Unshuffle();
    }
    ScheduleRefresh();
}

void Player::SetRepeat(bool on)
{
    settings.repeat = on;
    ScheduleRefresh();
}

void Player::ApplySettings()
{
    audio_.SetVolume(settings.volume);
    audio_.SetCrossfade(settings.crossfade ? settings.crossfadeSeconds : 0.0);
    audio_.SetLevelling(settings.levelling);
    audio_.SetEqualizer(settings.equalizer, settings.bands);
    audio_.SetSpectrumDelay(80 + settings.visualizerSync);
    audio_.SetExclusive(settings.exclusive);
}

HRESULT WINAPI Player::OutputProps::GetValueAsObject(int id, REFIID iid, void** value)
{
    if (id != AIMP_PLAYER_PROPID_OUTPUT)
        return E_FAIL;
    if (iid == IID_IAIMPString) {
        std::wstring device = player->audio_.Device();
        *value = NewString(kOutputPrefix + (device.empty() ? std::wstring(kDefaultOutput) : device));
        return S_OK;
    }
    if (iid != IID_IAIMPObjectList)
        return E_NOINTERFACE;
    IAIMPObjectList* list = NewObjectList();
    std::vector<std::wstring> names = player->audio_.Devices();
    names.insert(names.begin(), kDefaultOutput);
    for (const std::wstring& name : names) {
        IAIMPString* text = NewString(kOutputPrefix + name);
        list->Add(text);
        text->Release();
    }
    *value = list;
    return S_OK;
}

HRESULT WINAPI Player::OutputProps::SetValueAsObject(int id, IUnknown* value)
{
    if (id != AIMP_PLAYER_PROPID_OUTPUT)
        return E_FAIL;
    std::wstring name = FriendlyOutputName(TextOf(value));
    if (name == kDefaultOutput)
        name.clear();
    if (!player->audio_.SetDevice(name))
        return E_FAIL;
    player->settings.device = name;
    return S_OK;
}

// ------ playlists and queue

HRESULT Player::Give(Playlist* from, IAIMPPlaylist** to)
{
    *to = from;
    if (!from)
        return E_FAIL;
    from->AddRef();
    return S_OK;
}

HRESULT WINAPI Player::CreatePlaylist(IAIMPString* name, BOOL activate, IAIMPPlaylist** playlist)
{
    auto* list = new Playlist();
    list->player = this;
    list->props.list = list;
    list->name = TextOf(name);
    list->id = L"midnight-" + std::to_wstring(nextId_++);
    playlists_.push_back(list);
    if (activate)
        active_ = list;
    return Give(list, playlist);
}

HRESULT WINAPI Player::SetActivePlaylist(IAIMPPlaylist* playlist)
{
    active_ = static_cast<Playlist*>(playlist);
    return S_OK;
}

HRESULT WINAPI Player::GetLoadedPlaylistByName(IAIMPString* name, IAIMPPlaylist** playlist)
{
    std::wstring wanted = TextOf(name);
    for (Playlist* list : playlists_) {
        if (list->name == wanted)
            return Give(list, playlist);
    }
    return Give(nullptr, playlist);
}

HRESULT WINAPI Player::Add(IAIMPPlaylistItem* item, BOOL insertAtBeginning)
{
    if (!item)
        return E_POINTER;
    item->AddRef();
    queue_.insert(insertAtBeginning ? queue_.begin() : queue_.end(), static_cast<PlaylistEntry*>(item));
    ScheduleRefresh();
    return S_OK;
}

HRESULT WINAPI Player::AddList(IAIMPObjectList* list, BOOL insertAtBeginning)
{
    if (!list)
        return E_POINTER;
    for (int i = 0; i < list->GetCount(); ++i) {
        IAIMPPlaylistItem* item = nullptr;
        int from = insertAtBeginning ? list->GetCount() - 1 - i : i;
        if (SUCCEEDED(list->GetObject(from, IID_IAIMPPlaylistItem, (void**)&item)) && item) {
            Add(item, insertAtBeginning);
            item->Release();
        }
    }
    return S_OK;
}

HRESULT WINAPI Player::Delete(IAIMPPlaylistItem* item)
{
    auto found = std::find(queue_.begin(), queue_.end(), item);
    if (found == queue_.end())
        return E_INVALIDARG;
    queue_.erase(found);
    item->Release();
    ScheduleRefresh();
    return S_OK;
}

HRESULT WINAPI Player::Delete2(IAIMPPlaylist* playlist)
{
    for (int i = (int)queue_.size() - 1; i >= 0; --i) {
        if (queue_[i]->owner == playlist)
            Delete(queue_[i]);
    }
    return S_OK;
}

HRESULT WINAPI Player::Move(IAIMPPlaylistItem* item, int targetIndex)
{
    auto found = std::find(queue_.begin(), queue_.end(), item);
    return found == queue_.end() ? E_INVALIDARG : Move2((int)(found - queue_.begin()), targetIndex);
}

HRESULT WINAPI Player::Move2(int itemIndex, int targetIndex)
{
    int count = (int)queue_.size();
    if (itemIndex < 0 || targetIndex < 0 || itemIndex >= count || targetIndex >= count)
        return E_INVALIDARG;
    PlaylistEntry* item = queue_[itemIndex];
    queue_.erase(queue_.begin() + itemIndex);
    queue_.insert(queue_.begin() + targetIndex, item);
    ScheduleRefresh();
    return S_OK;
}

HRESULT WINAPI Player::GetItem(int index, REFIID iid, void** object)
{
    return index >= 0 && index < (int)queue_.size() ? queue_[index]->QueryInterface(iid, object) : E_INVALIDARG;
}

// ------ app_state.tsv: "name<TAB>value" lines, then the open playlist as "song<TAB>order<TAB>path" lines

void Player::Save()
{
    if (dir_.empty())
        return;
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << "volume\t" << settings.volume << "\nshuffle\t" << settings.shuffle << "\nrepeat\t" << settings.repeat
        << "\ncrossfade\t" << settings.crossfade << "\ncrossfade_seconds\t" << settings.crossfadeSeconds << "\nlevelling\t"
        << settings.levelling << "\nvisualizer_sync\t" << settings.visualizerSync << "\nequalizer\t"
        << settings.equalizer << "\nexclusive\t" << settings.exclusive << "\nbands\t";
    for (float gain : settings.bands)
        out << gain << ' ';
    out << "\ndevice\t" << Utf8(settings.device) << "\nwindow\t" << Utf8(window_place) << "\n";
    if (current_ && current_->owner) {
        Playlist* list = current_->owner;
        double position = 0;
        GetPosition(&position);
        out << "list\t" << Utf8(list->name) << "\nshuffled\t" << list->shuffled << "\nindex\t" << current_->index
            << "\nposition\t" << position << "\n";
        for (PlaylistEntry* item : list->items)
            out << "song\t" << item->order << '\t' << Utf8(item->path) << "\n";
    }
    AtomicWriteBytes(dir_ + L"\\app_state.tsv", out.str());
}

void Player::Load()
{
    std::istringstream in(ReadFileBytes(dir_ + L"\\app_state.tsv"));
    std::string line;
    Playlist* list = nullptr;
    int index = -1;
    while (std::getline(in, line)) {
        size_t tab = line.find('\t');
        if (tab == std::string::npos)
            continue;
        std::string name = line.substr(0, tab), value = line.substr(tab + 1);
        double number = atof(value.c_str());
        if (!std::isfinite(number))
            number = 0;
        if (name == "volume")
            settings.volume = (float)std::max(0.0, std::min(1.0, number));
        else if (name == "shuffle")
            settings.shuffle = number != 0;
        else if (name == "repeat")
            settings.repeat = number != 0;
        else if (name == "crossfade")
            settings.crossfade = number != 0;
        else if (name == "crossfade_seconds")
            settings.crossfadeSeconds = std::max(1.0, std::min(12.0, number));
        else if (name == "levelling")
            settings.levelling = number != 0;
        else if (name == "visualizer_sync")
            settings.visualizerSync = (int)std::max(-60.0, std::min(120.0, std::round(number)));
        else if (name == "equalizer")
            settings.equalizer = number != 0;
        else if (name == "exclusive")
            settings.exclusive = number != 0;
        else if (name == "bands") {
            std::istringstream gains(value);
            for (float& gain : settings.bands) {
                if (gains >> gain)
                    gain = std::max(-15.0f, std::min(15.0f, gain));
                else
                    gain = 0;
            }
        } else if (name == "device")
            settings.device = FromUtf8(value);
        else if (name == "window")
            window_place = FromUtf8(value);
        else if (name == "list") {
            IAIMPString* text = NewString(FromUtf8(value));
            IAIMPPlaylist* made = nullptr;
            CreatePlaylist(text, TRUE, &made);
            text->Release();
            made->Release();
            list = active_;
        } else if (name == "shuffled" && list)
            list->shuffled = number != 0;
        else if (name == "index")
            index = (int)number;
        else if (name == "position")
            restoredPosition_ = std::max(0.0, number);
        else if (name == "song" && list) {
            size_t second = value.find('\t');
            if (second == std::string::npos)
                continue;
            list->Insert(FromUtf8(value.substr(second + 1)), -1);
            list->items.back()->order = (int)number;
        }
    }
    if (list && index >= 0 && index < (int)list->items.size()) {
        playing_ = list;
        current_ = list->items[index];
        current_->AddRef();
        restored_ = true;
    }
}
