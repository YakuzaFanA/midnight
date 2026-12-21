#pragma once
#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "ui_view.h"

namespace midnight {

enum class PlayerState { Stopped = 0, Paused = 1, Playing = 2 };

enum class PlayerEvent {
    StreamStart,
    StreamStartSubtrack,
    StreamEnd,
    StateChanged,
    PositionTick,
    Seeked,
    TrackInfoChanged,
    OutputsChanged,
    QueueChanged,
    SettingsChanged,
};

enum StreamEndFlag {
    kStreamEndOfQueue = 1 << 0,
    kStreamEndOfPlaylist = 1 << 1,
    kStreamEndHasNextTrack = 1 << 2,
};

enum class MouseButton { Left, Right };

enum KeyModifier : unsigned {
    kModCtrl = 1 << 0,
    kModShift = 1 << 1,
};

class Playlist;

class PlaylistItem {
public:
    virtual ~PlaylistItem() = default;
    virtual const std::wstring& Path() const = 0;
    virtual int Index() const = 0;
    virtual Playlist* Owner() const = 0;
    virtual TrackItem Info() const = 0;
};

using PlaylistItemPtr = std::shared_ptr<PlaylistItem>;

class Playlist {
public:
    virtual ~Playlist() = default;
    virtual const std::wstring& Name() const = 0;
    virtual const std::wstring& Id() const = 0;
    virtual int PlayingIndex() const = 0;
    virtual int Count() const = 0;
    virtual PlaylistItemPtr Item(int index) const = 0;
    virtual PlaylistItemPtr Add(const std::wstring& path, int insertAt = -1) = 0;
    virtual void AddList(const std::vector<std::wstring>& paths, int insertAt = -1) = 0;
    virtual bool Remove(const PlaylistItemPtr& item) = 0;
    virtual bool RemoveAt(int index) = 0;
    virtual void Clear() = 0;
};

class PlaybackQueue {
public:
    virtual ~PlaybackQueue() = default;
    virtual int Count() const = 0;
    virtual PlaylistItemPtr Item(int index) const = 0;
    virtual bool Add(const PlaylistItemPtr& item, bool playNext = false) = 0;
    virtual bool Remove(const PlaylistItemPtr& item) = 0;
    virtual void RemovePlaylist(Playlist* playlist) = 0;
    virtual bool MoveAt(int fromIndex, int toIndex) = 0;
};

class PlayerHost {
public:
    virtual ~PlayerHost() = default;

    virtual bool PlayItem(const PlaylistItemPtr& item) = 0;
    virtual bool PlayList(Playlist* playlist) = 0;
    virtual void Next() = 0;
    virtual void Previous() = 0;
    virtual void TogglePlay() = 0;
    virtual PlayerState State() const = 0;
    virtual bool Pause() = 0;
    virtual bool Resume() = 0;
    virtual void Stop() = 0;
    virtual double Duration() const = 0;
    virtual double Position() const = 0;
    virtual bool SetPosition(double seconds) = 0;
    virtual float Volume() const = 0;
    virtual void SetVolume(float level) = 0;
    // A spoken line mixed into the player's own output (needed in exclusive mode). False: play it another way.
    virtual bool PlayVoice(const std::wstring&) { return false; }
    virtual void StopVoice() {}
    virtual bool VoicePlaying() const { return false; }
    virtual double VoicePosition() const { return 0; }
    virtual bool Shuffle() const = 0;
    virtual void SetShuffle(bool on) = 0;
    virtual bool Repeat() const = 0;
    virtual void SetRepeat(bool on) = 0;
    virtual bool RepeatOne() const = 0;  // the current song again and again; only with Repeat on
    virtual void SetRepeatOne(bool on) = 0;
    virtual bool Crossfade() const = 0;
    virtual void SetCrossfade(bool on) = 0;
    // What "Normalize volume" is doing to the current song, for under the seek bar; empty when it does nothing
    virtual std::wstring LevelNote() const { return {}; }
    // Every song in the library, so their loudness can be measured ahead of time
    virtual void SetLibraryPaths(std::vector<std::wstring>) {}
    virtual bool Equalizer() const = 0;
    virtual void SetEqualizer(bool on) = 0;
    virtual bool CurrentTrackInfo(TrackItem& out) = 0;
    virtual PlaylistItemPtr CurrentItem() const = 0;

    virtual std::wstring OutputDevice() const = 0;
    virtual std::vector<std::wstring> OutputDevices() const = 0;
    virtual bool SetOutputDevice(const std::wstring& name) = 0;

    virtual Playlist* CreatePlaylist(const std::wstring& name, bool activate = true) = 0;
    virtual Playlist* ActivePlaylist() const = 0;
    virtual void SetActivePlaylist(Playlist* playlist) = 0;
    virtual Playlist* PlayingPlaylist() const = 0;
    virtual Playlist* FindPlaylistByName(const std::wstring& name) const = 0;
    virtual PlaybackQueue& Queue() = 0;
    virtual const PlaybackQueue& Queue() const = 0;
};

class WindowEvents {
public:
    virtual ~WindowEvents() = default;
    virtual void OnDestroyed() = 0;
    virtual void OnPaint(HDC canvas, const RECT& bounds) = 0;
    virtual void OnMouseDoubleClick(MouseButton button, int x, int y, unsigned modifiers) = 0;
    virtual void OnMouseDown(MouseButton button, int x, int y, unsigned modifiers) = 0;
    virtual void OnMouseMove(int x, int y, unsigned modifiers) = 0;
    virtual void OnMouseLeave() = 0;
    virtual void OnMouseUp(MouseButton button, int x, int y, unsigned modifiers) = 0;
    virtual void OnMouseWheel(int delta, int x, int y, unsigned modifiers) = 0;
    virtual void OnKeyDown(uint16_t key, unsigned modifiers) = 0;
    virtual void OnKeyPress(wchar_t ch) = 0;
};

class WindowHost {
public:
    virtual ~WindowHost() = default;
    virtual HWND Handle() const = 0;
    virtual void SetBounds(const RECT& bounds) = 0;
    virtual void Show() = 0;
    virtual void Hide() = 0;
    virtual void Focus() = 0;
    virtual void Invalidate() = 0;
};

class AppHost {
public:
    virtual ~AppHost() = default;
    virtual PlayerHost* Player() = 0;
    virtual void SetEventHandler(std::function<void(PlayerEvent, int)> handler) = 0;
    virtual WindowHost* AttachWindow(WindowEvents* events) = 0;
    virtual void DetachWindow() = 0;
    virtual void ReadSettings(SettingsState& settings) = 0;
    virtual void ApplySettings(const SettingsState& settings) = 0;
    virtual std::array<float, 32> Spectrum() = 0;
    virtual int Waveform(float* stereo, int frames) = 0;
    virtual bool ReadTrackInfo(const std::wstring& path, TrackItem& track) = 0;
};

}  // namespace midnight

bool StartMidnight(midnight::AppHost* host);
void OpenMidnight();
void StopMidnight();
