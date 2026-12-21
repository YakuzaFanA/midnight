#include "ui_text.h"
#include "player.h"

#include <propkey.h>
#include <propsys.h>
#include <propvarutil.h>
#include <shobjidl.h>

#include <algorithm>
#include <cerrno>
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
    PROPVARIANT number;
    PropVariantInit(&number);
    ULONG trackNumber = 0;
    if (SUCCEEDED(store->GetValue(PKEY_Music_TrackNumber, &number)) &&
        SUCCEEDED(PropVariantToUInt32(number, &trackNumber)))
        track.trackNumber = trackNumber;
    PropVariantClear(&number);
    std::wstring disc;
    text(PKEY_Music_PartOfSet, disc);
    const auto start = disc.find_first_not_of(L" \t");
    if (start != std::wstring::npos && disc[start] >= L'0' && disc[start] <= L'9') {
        wchar_t* end = nullptr;
        errno = 0;
        const auto parsed = std::wcstoul(disc.c_str() + start, &end, 10);
        if (errno != ERANGE && (!*end || *end == L'/'))
            track.discNumber = parsed;
    }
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

// ---------------------------------------------------------------- playlists

midnight::Playlist* PlaylistEntry::Owner() const { return owner; }
TrackItem PlaylistEntry::Info() const { return player->Info(path); }

int Playlist::PlayingIndex() const
{
    PlaylistEntry* playing = player->current();
    return playing && playing->owner == this ? playing->index : -1;
}

midnight::PlaylistItemPtr Playlist::Item(int index) const
{
    return index >= 0 && index < (int)items.size() ? items[index] : nullptr;
}

void Playlist::Reindex()
{
    for (int i = 0; i < (int)items.size(); ++i)
        items[i]->index = i;
}

std::shared_ptr<PlaylistEntry> Playlist::Insert(const std::wstring& path, int at)
{
    auto item = std::make_shared<PlaylistEntry>();
    item->player = player;
    item->owner = this;
    item->path = path;
    if (at < 0 || at >= (int)items.size()) {
        for (const auto& other : items)
            item->order = std::max(item->order, other->order + 1);
        item->index = (int)items.size();
        items.push_back(item);
        return item;
    }
    item->order = at > 0 ? items[at - 1]->order : items[at]->order;
    items.insert(items.begin() + at, item);
    return item;
}

void Playlist::ClearItems()
{
    for (const auto& item : items)
        item->owner = nullptr;
    items.clear();
    shuffled = false;
}

void Playlist::Shuffle(const PlaylistEntry* first)
{
    std::shuffle(items.begin(), items.end(), player->random_);
    auto found = std::find_if(items.begin(), items.end(), [&](const auto& item) { return item.get() == first; });
    if (found != items.end())
        std::iter_swap(items.begin(), found);
    shuffled = true;
    Reindex();
}

void Playlist::Unshuffle()
{
    std::stable_sort(items.begin(), items.end(),
                     [](const auto& a, const auto& b) { return a->order < b->order; });
    shuffled = false;
    Reindex();
}

midnight::PlaylistItemPtr Playlist::Add(const std::wstring& path, int insertAt)
{
    if (path.empty())
        return nullptr;
    auto item = Insert(path, insertAt);
    Reindex();
    player->ScheduleRefresh();
    return item;
}

void Playlist::AddList(const std::vector<std::wstring>& paths, int insertAt)
{
    int at = insertAt >= 0 && insertAt < (int)items.size() ? insertAt : -1;
    int order = 0;
    for (const auto& item : items)
        order = std::max(order, item->order);
    for (const std::wstring& path : paths) {
        if (path.empty())
            continue;
        if (at >= 0) {
            Insert(path, at++);
            continue;
        }
        auto item = std::make_shared<PlaylistEntry>();
        item->player = player;
        item->owner = this;
        item->path = path;
        item->order = ++order;
        items.push_back(std::move(item));
    }
    Reindex();
    player->ScheduleRefresh();
}

bool Playlist::Remove(const midnight::PlaylistItemPtr& item)
{
    auto found = std::find_if(items.begin(), items.end(), [&](const auto& entry) { return entry.get() == item.get(); });
    return found != items.end() && RemoveAt((int)(found - items.begin()));
}

bool Playlist::RemoveAt(int index)
{
    if (index < 0 || index >= (int)items.size())
        return false;
    auto item = items[index];
    items.erase(items.begin() + index);
    Reindex();
    item->owner = nullptr;
    // the playing song, already taken out, keeps its place so Next carries on there: songs before it move it up
    auto& playing = player->current_;
    if (playing && playing != item && !playing->owner && player->playing_ == this && index < playing->index)
        --playing->index;
    player->queue_.Remove(item);  // a song that left its playlist is not in the queue either
    player->ScheduleRefresh();
    return true;
}

void Playlist::Clear()
{
    player->queue_.RemovePlaylist(this);
    ClearItems();
    player->ScheduleRefresh();
}

// ---------------------------------------------------------------- queue

midnight::PlaylistItemPtr PlaybackQueue::Item(int index) const
{
    return index >= 0 && index < (int)items.size() ? items[index] : nullptr;
}

bool PlaybackQueue::Add(const midnight::PlaylistItemPtr& item, bool playNext)
{
    auto entry = std::dynamic_pointer_cast<PlaylistEntry>(item);
    if (!entry)
        return false;
    items.insert(playNext ? items.begin() : items.end(), std::move(entry));
    player->ScheduleRefresh();
    return true;
}

bool PlaybackQueue::Remove(const midnight::PlaylistItemPtr& item)
{
    auto found = std::find_if(items.begin(), items.end(), [&](const auto& entry) { return entry.get() == item.get(); });
    if (found == items.end())
        return false;
    items.erase(found);
    player->ScheduleRefresh();
    return true;
}

void PlaybackQueue::RemovePlaylist(midnight::Playlist* playlist)
{
    bool changed = false;
    for (int i = (int)items.size() - 1; i >= 0; --i) {
        if (items[i]->owner == playlist) {
            items.erase(items.begin() + i);
            changed = true;
        }
    }
    if (changed)
        player->ScheduleRefresh();
}

bool PlaybackQueue::MoveAt(int fromIndex, int toIndex)
{
    int count = (int)items.size();
    if (fromIndex < 0 || toIndex < 0 || fromIndex >= count || toIndex >= count)
        return false;
    auto item = items[fromIndex];
    items.erase(items.begin() + fromIndex);
    items.insert(items.begin() + toIndex, std::move(item));
    player->ScheduleRefresh();
    return true;
}

// ---------------------------------------------------------------- player

Player::Player(const std::wstring& dataDir, void (*readTags)(TrackItem&))
    : dir_(dataDir), readTags_(readTags ? readTags : ReadTags)
{
    queue_.player = this;
    Load();
}

Player::~Player()
{
    Close();
    queue_.items.clear();
    next_.reset();
    current_.reset();
    playlists_.clear();
}

bool Player::Open(HWND window, bool silent)
{
    window_ = window;
    Audio::SetLoudnessCache(dir_ + L"\\loudness.tsv");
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

void Player::Fire(midnight::PlayerEvent event, int param)
{
    if (window_ && audio_.Playing())
        SetTimer(window_, kTickTimer, 500, nullptr);
    else if (window_)
        KillTimer(window_, kTickTimer);
    if (onEvent)
        onEvent(event, param);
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
    if ((tagsReady || track.album.empty()) && !path.empty()) {
        std::lock_guard<std::mutex> lock(tagsMutex_);
        auto [tags, inserted] = fileTags_.try_emplace(key);
        if (inserted && !stopTags_) {
            pendingTags_.push_back(path);
            if (!tagWorker_.joinable())
                tagWorker_ = std::thread(&Player::ReadPendingTags, this, window_);
            tagsChanged_.notify_one();
        }
        const auto& fileTags = tags->second;
        if (tagsReady)
            *tagsReady = !fileTags.path.empty();
        if (track.title.empty()) track.title = fileTags.title;
        if (track.artist.empty()) track.artist = fileTags.artist;
        if (track.album.empty()) track.album = fileTags.album;
        if (track.genre.empty()) track.genre = fileTags.genre;
        if (track.bpm <= 0) track.bpm = fileTags.bpm;
        if (track.duration <= 0) track.duration = fileTags.duration;
        track.trackNumber = fileTags.trackNumber;
        track.discNumber = fileTags.discNumber;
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
    Fire(midnight::PlayerEvent::TrackInfoChanged);
    Fire(midnight::PlayerEvent::QueueChanged);
}

// ------ what plays next

std::shared_ptr<PlaylistEntry> Player::FindNext() const
{
    if (!queue_.items.empty())
        return queue_.items.front();
    Playlist* list = current_ && current_->owner ? current_->owner : playing_;
    if (!list || list->items.empty())
        return nullptr;
    int index = !current_ ? 0 : current_->owner ? current_->index + 1 : current_->index;
    if (index < (int)list->items.size())
        return list->items[index];
    return settings.repeat ? list->items.front() : nullptr;
}

std::shared_ptr<PlaylistEntry> Player::FindAfter() const
{
    return settings.repeatOne && current_ ? current_ : FindNext();  // the Next button still moves on
}

void Player::TakeFromQueue(const std::shared_ptr<PlaylistEntry>& item)
{
    auto queued = std::find_if(queue_.items.begin(), queue_.items.end(),
                               [&](const auto& entry) { return entry.get() == item.get(); });
    if (queued == queue_.items.end())
        return;
    queue_.items.erase(queued);
    // Queued songs sit anywhere in the playlist. Right behind the song before it, the list carries on from there
    if (item->owner && current_ && current_->owner == item->owner && current_.get() != item.get()) {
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
    auto next = FindAfter();
    if (next == next_)
        return;
    next_ = next;
    audio_.SetNext(next_ ? next_->path : L"");
}

void Player::SetCurrent(const std::shared_ptr<PlaylistEntry>& item)
{
    TakeFromQueue(item);
    current_ = item;
    if (item->owner)
        playing_ = item->owner;
    next_.reset();
    needNext_ = restored_ = false;
    if (settings.shuffle && playing_ && !playing_->shuffled)
        playing_->Shuffle(item.get());
}

bool Player::Start(const std::shared_ptr<PlaylistEntry>& item)
{
    if (streaming_)
        Fire(midnight::PlayerEvent::StreamEnd, midnight::kStreamEndHasNextTrack);
    streaming_ = false;
    SetCurrent(item);
    if (!audio_.Play(item->path))
        return false;
    streaming_ = true;
    Fire(midnight::PlayerEvent::StreamStart);
    Fire(midnight::PlayerEvent::StateChanged, (int)State());
    Save();
    return true;
}

void Player::StartOrSkip(std::shared_ptr<PlaylistEntry> item)
{
    // Songs that were moved or deleted are skipped, once round the list at most
    size_t tries = queue_.items.size() + (item && item->owner ? item->owner->items.size() : 1);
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
    Fire(midnight::PlayerEvent::StreamEnd, midnight::kStreamEndOfPlaylist | midnight::kStreamEndOfQueue);
    Fire(midnight::PlayerEvent::StateChanged, (int)midnight::PlayerState::Stopped);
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
        Fire(midnight::PlayerEvent::StreamEnd, midnight::kStreamEndHasNextTrack);
        SetCurrent(next_);
        Fire(midnight::PlayerEvent::StreamStart);
        Save();
    } else if (event == (WPARAM)AudioEvent::Ended) {
        if (auto next = FindAfter())
            StartOrSkip(next);
        else
            Finish();
    }
}

void Player::Tick()
{
    if (audio_.Playing())
        Fire(midnight::PlayerEvent::PositionTick);
}

// ------ controls

void Player::Next()
{
    if (auto next = FindNext())
        StartOrSkip(next);
}

void Player::Previous()
{
    double position = Position();
    bool first = !current_ || !current_->owner || current_->index == 0;
    if (first || position > 3.0) {
        SetPosition(0);
        return;
    }
    StartOrSkip(current_->owner->items[current_->index - 1]);
}

void Player::TogglePlay()
{
    midnight::PlayerState state = State();
    if (state == midnight::PlayerState::Playing)
        Pause();
    else if (state == midnight::PlayerState::Paused)
        Resume();
    else if (current_)
        StartOrSkip(current_);
    else if (active_ && !active_->items.empty())
        StartOrSkip(active_->items.front());
}

bool Player::PlayItem(const midnight::PlaylistItemPtr& item)
{
    auto entry = std::dynamic_pointer_cast<PlaylistEntry>(item);
    if (!entry)
        return false;
    if (Start(entry))
        return true;
    Next();
    return State() != midnight::PlayerState::Stopped;
}

bool Player::PlayList(midnight::Playlist* playlist)
{
    auto* list = dynamic_cast<Playlist*>(playlist);
    return list && !list->items.empty() && PlayItem(list->items.front());
}

midnight::PlayerState Player::State() const
{
    if (audio_.Playing())
        return midnight::PlayerState::Playing;
    return audio_.Paused() || restored_ ? midnight::PlayerState::Paused : midnight::PlayerState::Stopped;
}

bool Player::Pause()
{
    if (State() != midnight::PlayerState::Playing)
        return false;
    audio_.Pause();
    Fire(midnight::PlayerEvent::StateChanged, (int)midnight::PlayerState::Paused);
    return true;
}

bool Player::Resume()
{
    if (restored_) {
        restored_ = false;
        if (!audio_.Play(current_->path, true)) {
            Next();
            return true;
        }
        audio_.SetPosition(restoredPosition_);
        streaming_ = true;
        // "Subtrack": the song counts as heard from here on, not from its beginning
        Fire(midnight::PlayerEvent::StreamStartSubtrack);
    }
    if (!audio_.Paused())
        return false;
    audio_.Resume();
    Fire(midnight::PlayerEvent::StateChanged, (int)midnight::PlayerState::Playing);
    return true;
}

void Player::Stop()
{
    if (State() != midnight::PlayerState::Stopped)
        Finish();
    restored_ = false;
}

double Player::Duration() const
{
    return restored_ && current_ ? const_cast<Player*>(this)->Info(current_->path).duration : audio_.Duration();
}

double Player::Position() const
{
    return restored_ ? restoredPosition_ : audio_.Position();
}

bool Player::SetPosition(double seconds)
{
    if (restored_)
        restoredPosition_ = std::max(0.0, seconds);
    else if (!audio_.SetPosition(std::max(0.0, seconds)))
        return false;
    Fire(midnight::PlayerEvent::Seeked);
    return true;
}

void Player::SetVolume(float level)
{
    settings.volume = std::isfinite(level) ? std::max(0.0f, std::min(1.0f, level)) : 1.0f;
    audio_.SetVolume(settings.volume);
}

bool Player::CurrentTrackInfo(TrackItem& out)
{
    if (!current_ || State() == midnight::PlayerState::Stopped)
        return false;
    out = Info(current_->path);
    // Linux learns the length a moment after the song starts: keep the one from the tags until then
    if (!restored_ && audio_.Duration() > 0)
        out.duration = (int)std::lround(audio_.Duration());
    return true;
}

void Player::SetShuffle(bool on)
{
    settings.shuffle = on;
    Playlist* list = current_ && current_->owner ? current_->owner : playing_;
    if (list && on != list->shuffled) {
        if (on)
            list->Shuffle(current_.get());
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

void Player::SetRepeatOne(bool on)
{
    settings.repeatOne = on;
    ScheduleRefresh();
}

void Player::SetCrossfade(bool on)
{
    settings.crossfade = on;
    ApplySettings();
}

std::wstring Player::LevelNote() const
{
    double db = 0;
    bool measuring = false;
    if (!audio_.LevelDb(db, measuring))
        return {};
    if (measuring)
        return L"ReplayGain: measuring";
    wchar_t text[48];
    swprintf_s(text, L"ReplayGain %+.1f dB", db);
    return text;
}

void Player::SetLibraryPaths(std::vector<std::wstring> paths)
{
    if (paths == libraryPaths_)
        return;
    libraryPaths_ = std::move(paths);
    scanned_ = false;
    UpdateScan();
}

// The library is measured ahead of time only while "Normalize volume" is on
void Player::UpdateScan()
{
    if (settings.levelling && !scanned_) {
        scanned_ = true;
        audio_.ScanLibrary(libraryPaths_);
    } else if (!settings.levelling && scanned_) {
        scanned_ = false;
        audio_.ScanLibrary({});
    }
}

void Player::SetEqualizer(bool on)
{
    settings.equalizer = on;
    ApplySettings();
}

void Player::ApplySettings()
{
    audio_.SetVolume(settings.volume);
    audio_.SetCrossfade(settings.crossfade ? settings.crossfadeSeconds : 0.0);
    audio_.SetLevelling(settings.levelling);
    audio_.SetEqualizer(settings.equalizer, settings.bands);
    audio_.SetEqualizerShape(settings.eqHz, settings.eqQ, settings.eqType);
    audio_.SetPreamp(settings.preamp, settings.autoPreamp);
    audio_.SetDither(settings.dither);
    audio_.SetSpectrumDelay(80 + settings.visualizerSync);
    audio_.SetExclusive(settings.exclusive);
    UpdateScan();
}

std::wstring Player::OutputDevice() const
{
    std::wstring device = audio_.Device();
    return kOutputPrefix + (device.empty() ? std::wstring(kDefaultOutput) : device);
}

std::vector<std::wstring> Player::OutputDevices() const
{
    std::vector<std::wstring> names = audio_.Devices();
    names.insert(names.begin(), kDefaultOutput);
    for (std::wstring& name : names)
        name = kOutputPrefix + name;
    return names;
}

bool Player::SetOutputDevice(const std::wstring& name)
{
    std::wstring wanted = FriendlyOutputName(name);
    if (wanted == kDefaultOutput)
        wanted.clear();
    if (!audio_.SetDevice(wanted))
        return false;
    settings.device = wanted;
    return true;
}

// ------ playlists

Playlist* Player::CreatePlaylist(const std::wstring& name, bool activate)
{
    auto list = std::make_unique<Playlist>();
    list->player = this;
    list->name = name;
    list->id = L"midnight-" + std::to_wstring(nextId_++);
    Playlist* raw = list.get();
    playlists_.push_back(std::move(list));
    if (activate)
        active_ = raw;
    return raw;
}

void Player::SetActivePlaylist(midnight::Playlist* playlist)
{
    active_ = dynamic_cast<Playlist*>(playlist);
}

Playlist* Player::FindPlaylistByName(const std::wstring& name) const
{
    for (const auto& list : playlists_) {
        if (list->name == name)
            return list.get();
    }
    return nullptr;
}

// ------ app_state.tsv: "name<TAB>value" lines, then the open playlist as "song<TAB>order<TAB>path" lines

void Player::Save()
{
    if (dir_.empty())
        return;
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << "volume\t" << settings.volume << "\nshuffle\t" << settings.shuffle << "\nrepeat\t" << settings.repeat << "\nrepeat_one\t" << settings.repeatOne
        << "\ncrossfade\t" << settings.crossfade << "\ncrossfade_seconds\t" << settings.crossfadeSeconds << "\nlevelling\t"
        << settings.levelling << "\nvisualizer_sync\t" << settings.visualizerSync << "\nequalizer\t"
        << settings.equalizer << "\npreamp\t" << settings.preamp << "\nauto_preamp\t" << settings.autoPreamp << "\ndither\t" << settings.dither << "\neq_count\t" << settings.eqCount
        << "\nexclusive\t" << settings.exclusive << "\nbands\t";
    for (float gain : settings.bands)
        out << gain << ' ';
    out << "\neq_hz\t";
    for (float hz : settings.eqHz)
        out << hz << ' ';
    out << "\neq_q\t";
    for (float q : settings.eqQ)
        out << q << ' ';
    out << "\neq_type\t";
    for (int type : settings.eqType)
        out << type << ' ';
    out << "\ndevice\t" << Utf8(settings.device) << "\nwindow\t" << Utf8(window_place) << "\n";
    if (current_ && current_->owner) {
        Playlist* list = current_->owner;
        out << "list\t" << Utf8(list->name) << "\nshuffled\t" << list->shuffled << "\nindex\t" << current_->index
            << "\nposition\t" << Position() << "\n";
        for (const auto& item : list->items)
            out << "song\t" << item->order << '\t' << Utf8(item->path) << "\n";
        for (const auto& item : queue_.items)  // by place in the list: the same song can be in it twice
            if (item->owner == list)
                out << "queued\t" << item->index << "\n";
    }
    AtomicWriteBytes(dir_ + L"\\app_state.tsv", out.str());
}

void Player::Load()
{
    std::istringstream in(ReadFileBytes(dir_ + L"\\app_state.tsv"));
    std::string line;
    Playlist* list = nullptr;
    int index = -1;
    std::vector<int> queued;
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
        else if (name == "repeat_one")
            settings.repeatOne = number != 0;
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
        else if (name == "preamp")
            settings.preamp = (float)std::max(-12.0, std::min(12.0, number));
        else if (name == "eq_count")
            settings.eqCount = (int)std::max(10.0, std::min(20.0, std::round(number)));
        else if (name == "dither")
            settings.dither = number != 0;
        else if (name == "auto_preamp")
            settings.autoPreamp = number != 0;
        else if (name == "exclusive")
            settings.exclusive = number != 0;
        else if (name == "eq_hz" || name == "eq_q") {
            std::istringstream values(value);
            values.imbue(std::locale::classic());
            const bool hz = name == "eq_hz";
            float read = 0;
            for (float& out : hz ? settings.eqHz : settings.eqQ)
                if (values >> read)
                    out = std::max(hz ? 20.0f : 0.2f, std::min(hz ? 20000.0f : 10.0f, read));
        } else if (name == "eq_type") {
            std::istringstream values(value);
            int read = 0;
            for (int& out : settings.eqType)
                if (values >> read)
                    out = std::max(0, std::min(2, read));
        } else if (name == "bands") {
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
        else if (name == "list")
            list = CreatePlaylist(FromUtf8(value), true);
        else if (name == "shuffled" && list)
            list->shuffled = number != 0;
        else if (name == "index")
            index = (int)number;
        else if (name == "queued")
            queued.push_back((int)number);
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
        restored_ = true;
        for (int place : queued)
            if (place >= 0 && place < (int)list->items.size() && place != index)
                queue_.items.push_back(list->items[place]);
    }
}
