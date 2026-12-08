#pragma once
#define NOMINMAX
#include <windows.h>

#include <map>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <random>
#include <string>
#include <thread>
#include <vector>

#include "apiCore.h"
#include "apiFileManager.h"
#include "apiMessages.h"
#include "apiObjects.h"
#include "apiPlayer.h"
#include "apiPlaylists.h"
#include "audio.h"
#include "ui_view.h"

// Midnight was written against AIMP's plugin interfaces. These classes are the app's own implementation of the ones it
// uses, so the same interface code (plugin/ui_host.cpp) runs without AIMP.

#define NOT_USED(signature) signature override { return E_NOTIMPL; }

template <class Interface>
struct Object : Interface {
    LONG refs = 1;
    virtual ~Object() = default;
    virtual bool Is(REFIID id) const = 0;
    HRESULT WINAPI QueryInterface(REFIID id, LPVOID* object) override
    {
        if (!object)
            return E_POINTER;
        *object = (id == IID_IUnknown || Is(id)) ? this : nullptr;
        if (!*object)
            return E_NOINTERFACE;
        this->AddRef();
        return S_OK;
    }
    ULONG WINAPI AddRef() override { return ++refs; }
    ULONG WINAPI Release() override
    {
        LONG left = --refs;
        if (left == 0)
            delete this;
        return left;
    }
};

template <class Interface>
struct Properties : Object<Interface> {
    void WINAPI BeginUpdate() override {}
    void WINAPI EndUpdate() override {}
    NOT_USED(HRESULT WINAPI Reset())
    NOT_USED(HRESULT WINAPI GetValueAsFloat(int, double*))
    NOT_USED(HRESULT WINAPI GetValueAsInt32(int, int*))
    NOT_USED(HRESULT WINAPI GetValueAsInt64(int, INT64*))
    NOT_USED(HRESULT WINAPI GetValueAsObject(int, REFIID, void**))
    NOT_USED(HRESULT WINAPI SetValueAsFloat(int, const double))
    NOT_USED(HRESULT WINAPI SetValueAsInt32(int, int))
    NOT_USED(HRESULT WINAPI SetValueAsInt64(int, const INT64))
    NOT_USED(HRESULT WINAPI SetValueAsObject(int, IUnknown*))
};

IAIMPString* NewString(const std::wstring& text);
IAIMPObjectList* NewObjectList();
std::wstring TextOf(IUnknown* string);

class Player;
struct Playlist;

struct PlaylistEntry : Properties<IAIMPPlaylistItem> {
    Player* player = nullptr;
    Playlist* owner = nullptr;  // null once the song is taken out of its playlist
    std::wstring path;
    int index = 0;  // its place in the playlist, or the place it had when it was taken out
    int order = 0;  // its place before shuffling
    bool Is(REFIID id) const override { return id == IID_IAIMPPlaylistItem || id == IID_IAIMPPropertyList; }
    HRESULT WINAPI GetValueAsInt32(int id, int* value) override;
    HRESULT WINAPI GetValueAsObject(int id, REFIID iid, void** value) override;
    HRESULT WINAPI ReloadInfo() override { return S_OK; }
};

struct Playlist : Object<IAIMPPlaylist> {
    struct Props : Properties<IAIMPPropertyList> {
        Playlist* list = nullptr;
        bool Is(REFIID id) const override { return id == IID_IAIMPPropertyList; }
        ULONG WINAPI AddRef() override { return list->AddRef(); }
        ULONG WINAPI Release() override { return list->Release(); }
        HRESULT WINAPI GetValueAsInt32(int id, int* value) override;
        HRESULT WINAPI GetValueAsObject(int id, REFIID iid, void** value) override;
    };
    Player* player = nullptr;
    Props props;
    std::wstring name, id;
    std::vector<PlaylistEntry*> items;
    bool shuffled = false;

    ~Playlist() override { Clear(); }
    bool Is(REFIID iid) const override { return iid == IID_IAIMPPlaylist; }
    HRESULT WINAPI QueryInterface(REFIID iid, LPVOID* object) override;
    void Insert(const std::wstring& path, int at);
    void Reindex();
    void Clear();
    void Shuffle(PlaylistEntry* first);  // puts `first` on top and every other song after it in random order
    void Unshuffle();

    HRESULT WINAPI Add(IUnknown* file, LongWord flags, int insertIn) override;
    HRESULT WINAPI AddList(IAIMPObjectList* list, LongWord flags, int insertIn) override;
    HRESULT WINAPI Delete(IAIMPPlaylistItem* item) override;
    HRESULT WINAPI Delete2(int itemIndex) override;
    HRESULT WINAPI DeleteAll() override;
    HRESULT WINAPI GetItem(int index, REFIID iid, void** object) override;
    int WINAPI GetItemCount() override { return (int)items.size(); }
    int WINAPI GetGroupCount() override { return 0; }
    HRESULT WINAPI BeginUpdate() override { return S_OK; }
    HRESULT WINAPI EndUpdate() override { return S_OK; }
    NOT_USED(HRESULT WINAPI Delete3(LongWord, TAIMPPlaylistDeleteProc, void*))
    NOT_USED(HRESULT WINAPI Sort(int))
    NOT_USED(HRESULT WINAPI Sort2(IAIMPString*))
    NOT_USED(HRESULT WINAPI Sort3(TAIMPPlaylistCompareProc*, void*))
    NOT_USED(HRESULT WINAPI Close(LongWord))
    NOT_USED(HRESULT WINAPI GetFiles(LongWord, IAIMPObjectList**))
    NOT_USED(HRESULT WINAPI MergeGroup(IAIMPPlaylistGroup*))
    NOT_USED(HRESULT WINAPI ReloadFromPreimage())
    NOT_USED(HRESULT WINAPI ReloadInfo(LongWord))
    NOT_USED(HRESULT WINAPI GetGroup(int, REFIID, void**))
    NOT_USED(HRESULT WINAPI ListenerAdd(IAIMPPlaylistListener*))
    NOT_USED(HRESULT WINAPI ListenerRemove(IAIMPPlaylistListener*))
};

// What the app remembers between runs, in app_state.tsv.
struct PlayerSettings {
    float volume = 1.0f;
    bool shuffle = false, repeat = false, crossfade = false, equalizer = false;
    bool exclusive = false;
    double crossfadeSeconds = 5.0;
    bool levelling = true;
    int visualizerSync = 0;  // ms the bars are moved from the measured match with the sound: -60 earlier .. +120 later
    std::array<float, Audio::kBands> bands{};
    std::wstring device;  // "" is the Windows default
};

class Player : public IAIMPServicePlayer, public IAIMPServicePlaylistManager, public IAIMPPlaylistQueue {
public:
    static const UINT kAudioMessage = WM_APP + 1, kRefreshNextMessage = WM_APP + 2, kTagsReadyMessage = WM_APP + 4;
    static const UINT_PTR kTickTimer = 1;

    explicit Player(const std::wstring& dataDir, void (*readTags)(TrackItem&) = nullptr);
    ~Player();
    bool Open(HWND window, bool silent = false);
    void Close();
    void OnAudio(WPARAM event, LPARAM serial);
    void RefreshNext();        // the queue or playlist changed: the song lined up next may be another one now
    void ScheduleRefresh();    // the same, once the current change is complete
    void Tick();               // on kTickTimer, which runs only while a song plays
    TrackItem Info(const std::wstring& path, bool* tagsReady = nullptr);
    void TagsReady();

    void Next();
    void Previous();
    void TogglePlay();
    void SetShuffle(bool on);
    void SetRepeat(bool on);
    std::array<float, Audio::kSpectrum> Spectrum() const { return audio_.Spectrum(); }
    int Waveform(float* stereo, int frames) const { return audio_.Waveform(stereo, frames); }
    bool ExclusiveAvailable() const { return audio_.ExclusiveAvailable(); }
    bool ExclusiveActive() const { return audio_.ExclusiveActive(); }
    void ApplySettings();  // after changing `settings` directly
    void Save();

    IAIMPMessageHook* hook = nullptr;
    PlayerSettings settings;
    PlaylistEntry* current() const { return current_; }
    std::wstring window_place;  // left, top, right, bottom, maximized: kept here so it is saved with the rest

    HRESULT WINAPI QueryInterface(REFIID id, LPVOID* object) override;
    ULONG WINAPI AddRef() override { return 1; }
    ULONG WINAPI Release() override { return 1; }

    // IAIMPServicePlayer
    HRESULT WINAPI Play2(IAIMPPlaylistItem* item) override;
    HRESULT WINAPI Play3(IAIMPPlaylist* playlist) override;
    HRESULT WINAPI GoToNext() override { Next(); return S_OK; }
    HRESULT WINAPI GoToPrev() override { Previous(); return S_OK; }
    HRESULT WINAPI GetDuration(double* seconds) override;
    HRESULT WINAPI GetPosition(double* seconds) override;
    HRESULT WINAPI SetPosition(const double seconds) override;
    HRESULT WINAPI GetVolume(float* level) override { *level = settings.volume; return S_OK; }
    HRESULT WINAPI SetVolume(const float level) override;
    HRESULT WINAPI GetInfo(IAIMPFileInfo** info) override;
    HRESULT WINAPI GetPlaylistItem(IAIMPPlaylistItem** item) override;
    int WINAPI GetState() override;
    HRESULT WINAPI Pause() override;
    HRESULT WINAPI Resume() override;
    HRESULT WINAPI Stop() override;
    NOT_USED(HRESULT WINAPI Play(IAIMPPlaybackQueueItem*))
    NOT_USED(HRESULT WINAPI Play4(IAIMPString*, LongWord))
    NOT_USED(HRESULT WINAPI GetMute(BOOL*))
    NOT_USED(HRESULT WINAPI SetMute(const BOOL))
    NOT_USED(HRESULT WINAPI StopAfterTrack())

    // IAIMPServicePlaylistManager
    HRESULT WINAPI CreatePlaylist(IAIMPString* name, BOOL activate, IAIMPPlaylist** playlist) override;
    HRESULT WINAPI GetActivePlaylist(IAIMPPlaylist** playlist) override { return Give(active_, playlist); }
    HRESULT WINAPI SetActivePlaylist(IAIMPPlaylist* playlist) override;
    HRESULT WINAPI GetPlayingPlaylist(IAIMPPlaylist** playlist) override { return Give(playing_, playlist); }
    HRESULT WINAPI GetLoadedPlaylistByName(IAIMPString* name, IAIMPPlaylist** playlist) override;
    int WINAPI GetLoadedPlaylistCount() override { return (int)playlists_.size(); }
    NOT_USED(HRESULT WINAPI CreatePlaylistFromFile(IAIMPString*, BOOL, IAIMPPlaylist**))
    NOT_USED(HRESULT WINAPI GetLoadedPlaylist(int, IAIMPPlaylist**))
    NOT_USED(HRESULT WINAPI GetLoadedPlaylistByID(IAIMPString*, IAIMPPlaylist**))

    // IAIMPPlaylistQueue
    HRESULT WINAPI Add(IAIMPPlaylistItem* item, BOOL insertAtBeginning) override;
    HRESULT WINAPI AddList(IAIMPObjectList* list, BOOL insertAtBeginning) override;
    HRESULT WINAPI Delete(IAIMPPlaylistItem* item) override;
    HRESULT WINAPI Delete2(IAIMPPlaylist* playlist) override;
    HRESULT WINAPI Move(IAIMPPlaylistItem* item, int targetIndex) override;
    HRESULT WINAPI Move2(int itemIndex, int targetIndex) override;
    HRESULT WINAPI GetItem(int index, REFIID iid, void** object) override;
    int WINAPI GetItemCount() override { return (int)queue_.size(); }

private:
    struct OutputProps : Properties<IAIMPPropertyList> {
        Player* player = nullptr;
        bool Is(REFIID id) const override { return id == IID_IAIMPPropertyList; }
        ULONG WINAPI AddRef() override { return 1; }
        ULONG WINAPI Release() override { return 1; }
        HRESULT WINAPI GetValueAsObject(int id, REFIID iid, void** value) override;
        HRESULT WINAPI SetValueAsObject(int id, IUnknown* value) override;
    };
    static HRESULT Give(Playlist* from, IAIMPPlaylist** to);
    void Fire(LongWord message, int param = 0);
    PlaylistEntry* FindNext() const;
    void TakeFromQueue(PlaylistEntry* item);  // a queued song starts: it leaves the queue and follows the current song
    void SetCurrent(PlaylistEntry* item);
    bool Start(PlaylistEntry* item);  // false when the file cannot be played
    void StartOrSkip(PlaylistEntry* item);
    void Finish();  // nothing left to play
    void Load();
    void ReadPendingTags(HWND window);

    Audio audio_;
    HWND window_ = nullptr;
    std::wstring dir_;
    OutputProps outputs_;
    std::vector<Playlist*> playlists_;
    Playlist *active_ = nullptr, *playing_ = nullptr;
    std::vector<PlaylistEntry*> queue_;
    PlaylistEntry *current_ = nullptr, *next_ = nullptr;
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
};
