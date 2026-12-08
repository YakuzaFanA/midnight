#pragma once
// "Listening to Midnight" in Discord: the song, artist, progress and cover shown on the user's profile, through the
// Discord app's local pipe (Rich Presence). Nothing goes to Discord's servers except through the user's own Discord app.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <condition_variable>
#include <mutex>
#include <string>
#include <thread>

namespace discord {

extern const char* kClientId;  // the "Midnight" application in the Discord Developer Portal
extern const char* kIcon;      // the Midnight icon art asset, for songs without a cover and as the small badge

struct Track {
    std::wstring path, title, artist, album;
    double position = 0, duration = 0;
    double clock = 0;         // seconds (any steady clock) when position was read, to tell a seek from playing on
    bool playing = false;
    bool dj = false;          // Midnight is hosting the set
    std::string coverUrl;     // an online cover for the album, or empty for the Midnight icon
};

// The SET_ACTIVITY arguments for a track (JSON), or the ones that clear the status when nothing is playing.
// now: seconds since 1970, used for the progress bar.
std::string ActivityJson(const Track& track, double now, DWORD pid);

// One Discord IPC frame: little-endian opcode and length, then the JSON.
std::string Frame(int opcode, const std::string& json);

// Whether a new track state needs sending: another song, play/pause, a seek, or the DJ switching. Discord allows
// about five updates in twenty seconds, so ordinary progress is never sent (Discord counts the time itself).
bool NeedsUpdate(const Track& sent, const Track& now, bool hasSent);


class Presence {
public:
    Presence();
    ~Presence();
    void Update(const Track& track);  // cheap: hands the latest state to the worker thread

private:
    void Run();
    bool Connect();
    bool Send(int opcode, const std::string& json);
    void Disconnect();

    std::mutex mutex_;
    std::condition_variable wake_;
    Track wanted_, sent_;
    bool hasWanted_ = false, hasSent_ = false, dirty_ = false, quit_ = false;
    HANDLE pipe_ = INVALID_HANDLE_VALUE;
    ULONGLONG lastAttempt_ = 0;
    std::thread worker_;
};

}  // namespace discord
