#pragma once
#define NOMINMAX
#include <windows.h>

#include <condition_variable>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <random>
#include <string>
#include <thread>
#include <vector>

#include "audio.h"
#include "audio_band.h"
#include "host_api.h"
#include "ui_view.h"

class Player;
struct Playlist;

struct PlaylistEntry : midnight::PlaylistItem {
    Player* player = nullptr;
    Playlist* owner = nullptr;  // null once the song is taken out of its playlist
    std::wstring path;
    int index = 0;  // its place in the playlist, or the place it had when it was taken out
    int order = 0;  // its place before shuffling

    const std::wstring& Path() const override { return path; }
    int Index() const override { return owner ? index : -1; }
    midnight::Playlist* Owner() const override;
    TrackItem Info() const override;
};

struct Playlist : midnight::Playlist {
    Player* player = nullptr;
    std::wstring name, id;
    std::vector<std::shared_ptr<PlaylistEntry>> items;
    bool shuffled = false;

    ~Playlist() override { ClearItems(); }

    const std::wstring& Name() const override { return name; }
    const std::wstring& Id() const override { return id; }
    int PlayingIndex() const override;
    int Count() const override { return (int)items.size(); }
    midnight::PlaylistItemPtr Item(int index) const override;
    midnight::PlaylistItemPtr Add(const std::wstring& path, int insertAt = -1) override;
    void AddList(const std::vector<std::wstring>& paths, int insertAt = -1) override;
    bool Remove(const midnight::PlaylistItemPtr& item) override;
    bool RemoveAt(int index) override;
    void Clear() override;

    std::shared_ptr<PlaylistEntry> Insert(const std::wstring& path, int at);
    void Reindex();
    void ClearItems();
    void Shuffle(const PlaylistEntry* first);  // puts `first` on top and every other song after it in random order
    void Unshuffle();
};

struct PlaybackQueue : midnight::PlaybackQueue {
    Player* player = nullptr;
    std::vector<std::shared_ptr<PlaylistEntry>> items;

    int Count() const override { return (int)items.size(); }
    midnight::PlaylistItemPtr Item(int index) const override;
    bool Add(const midnight::PlaylistItemPtr& item, bool playNext = false) override;
    bool Remove(const midnight::PlaylistItemPtr& item) override;
    void RemovePlaylist(midnight::Playlist* playlist) override;
    bool MoveAt(int fromIndex, int toIndex) override;
    void Take(const PlaylistEntry* item);
};

// What the app remembers between runs, in app_state.tsv.
struct PlayerSettings {
    float volume = 1.0f;
    bool shuffle = false, repeat = false, repeatOne = false, crossfade = false, equalizer = false;
    bool exclusive = false;
    double crossfadeSeconds = 5.0;
    bool levelling = true;
    int visualizerSync = 0;  // ms the bars are moved from the measured match with the sound: -60 earlier .. +120 later
    std::array<float, Audio::kBands> bands{};
    std::array<float, Audio::kBands> eqHz = midnight_audio::DefaultHz();
    std::array<float, Audio::kBands> eqQ = midnight_audio::DefaultQ();
    int eqCount = 10;  // points in use
    std::array<int, Audio::kBands> eqType{};
    float preamp = 0;
    bool autoPreamp = true;
    bool dither = true;
    std::wstring device;  // "" is the Windows default
};

class Player : public midnight::PlayerHost {
public:
    static const UINT kAudioMessage = WM_APP + 1, kRefreshNextMessage = WM_APP + 2, kTagsReadyMessage = WM_APP + 4;
    static const UINT_PTR kTickTimer = 1;

    explicit Player(const std::wstring& dataDir, void (*readTags)(TrackItem&) = nullptr);
    ~Player() override;
    bool Open(HWND window, bool silent = false);
    void Close();
    void OnAudio(WPARAM event, LPARAM serial);
    void RefreshNext();        // the queue or playlist changed: the song lined up next may be another one now
    void ScheduleRefresh();    // the same, once the current change is complete
    void Tick();               // on kTickTimer, which runs only while a song plays
    TrackItem Info(const std::wstring& path, bool* tagsReady = nullptr);
    void TagsReady();

    std::array<float, Audio::kSpectrum> Spectrum() const { return audio_.Spectrum(); }
    int Waveform(float* stereo, int frames) const { return audio_.Waveform(stereo, frames); }
    bool ExclusiveAvailable() const { return audio_.ExclusiveAvailable(); }
    bool ExclusiveActive() const { return audio_.ExclusiveActive(); }
    bool PlayVoice(const std::wstring& path) override { return audio_.PlayVoice(path); }
    void StopVoice() override { audio_.StopVoice(); }
    bool VoicePlaying() const override { return audio_.VoicePlaying(); }
    double VoicePosition() const override { return audio_.VoicePosition(); }
    void ApplySettings();  // after changing `settings` directly
    void Save();

    std::function<void(midnight::PlayerEvent, int)> onEvent;
    PlayerSettings settings;
    PlaylistEntry* current() const { return current_.get(); }
    std::wstring window_place;  // left, top, right, bottom, maximized: kept here so it is saved with the rest

    // midnight::PlayerHost
    bool PlayItem(const midnight::PlaylistItemPtr& item) override;
    bool PlayList(midnight::Playlist* playlist) override;
    void Next() override;
    void Previous() override;
    void TogglePlay() override;
    midnight::PlayerState State() const override;
    bool Pause() override;
    bool Resume() override;
    void Stop() override;
    double Duration() const override;
    double Position() const override;
    bool SetPosition(double seconds) override;
    float Volume() const override { return settings.volume; }
    void SetVolume(float level) override;
    bool Shuffle() const override { return settings.shuffle; }
    void SetShuffle(bool on) override;
    bool Repeat() const override { return settings.repeat; }
    void SetRepeat(bool on) override;
    bool RepeatOne() const override { return settings.repeatOne; }
    void SetRepeatOne(bool on) override;
    bool Crossfade() const override { return settings.crossfade; }
    void SetCrossfade(bool on) override;
    bool Equalizer() const override { return settings.equalizer; }
    void SetEqualizer(bool on) override;
    std::wstring LevelNote() const override;
    void SetLibraryPaths(std::vector<std::wstring> paths) override;
    bool CurrentTrackInfo(TrackItem& out) override;
    midnight::PlaylistItemPtr CurrentItem() const override { return current_; }

    std::wstring OutputDevice() const override;
    std::vector<std::wstring> OutputDevices() const override;
    bool SetOutputDevice(const std::wstring& name) override;

    Playlist* CreatePlaylist(const std::wstring& name, bool activate = true) override;
    Playlist* ActivePlaylist() const override { return active_; }
    void SetActivePlaylist(midnight::Playlist* playlist) override;
    Playlist* PlayingPlaylist() const override { return playing_; }
    Playlist* FindPlaylistByName(const std::wstring& name) const override;
    PlaybackQueue& Queue() override { return queue_; }
    const PlaybackQueue& Queue() const override { return queue_; }

private:
    void Fire(midnight::PlayerEvent event, int param = 0);
    std::shared_ptr<PlaylistEntry> FindNext() const;
    std::shared_ptr<PlaylistEntry> FindAfter() const;  // what follows when a song ends by itself
    void TakeFromQueue(const std::shared_ptr<PlaylistEntry>& item);
    void SetCurrent(const std::shared_ptr<PlaylistEntry>& item);
    bool Start(const std::shared_ptr<PlaylistEntry>& item);  // false when the file cannot be played
    void StartOrSkip(std::shared_ptr<PlaylistEntry> item);
    void Finish();  // nothing left to play
    void Load();
    void ReadPendingTags(HWND window);

    Audio audio_;
    std::vector<std::wstring> libraryPaths_;
    bool scanned_ = false;  // a scan was started for this list
    void UpdateScan();
    HWND window_ = nullptr;
    std::wstring dir_;
    std::vector<std::unique_ptr<Playlist>> playlists_;
    Playlist *active_ = nullptr, *playing_ = nullptr;
    PlaybackQueue queue_;
    std::shared_ptr<PlaylistEntry> current_, next_;
    bool needNext_ = false, refreshPosted_ = false;
    bool streaming_ = false;  // the interface was told a song started and not yet that it ended
    bool restored_ = false;  // current_ is the song from the last run, not opened until Play is pressed
    double restoredPosition_ = 0;
    int nextId_ = 1;
    std::mt19937 random_{std::random_device{}()};
    std::map<std::wstring, TrackItem> info_;
    void (*readTags_)(TrackItem&);
    std::mutex tagsMutex_;
    std::condition_variable tagsChanged_;
    std::deque<std::wstring> pendingTags_;
    std::map<std::wstring, TrackItem> fileTags_;
    bool stopTags_ = false;
    std::thread tagWorker_;
    FILETIME libraryTime_{};
    friend struct Playlist;
    friend struct PlaybackQueue;
};
