#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "../app/audio_band.h"
#include <windows.h>

#include <cmath>
#include <memory>
#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <utility>
#include <vector>

struct TrackItem {
    std::wstring path, title, artist, genre, art;
    int bpm = 0;
    int duration = 0;
    std::wstring album;
    unsigned trackNumber = 0;
    unsigned discNumber = 0;
};

struct PlaylistItem {
    std::wstring name, kind;
    std::vector<TrackItem> tracks;
    std::wstring subtitle;
    std::wstring cover;
    bool albumTagsPending = false;
};

struct QueueItem {
    TrackItem track;
    bool recommended = false;
};

struct Library {
    std::vector<PlaylistItem> lists;
};

// home.tsv: "P<TAB>name<TAB>kind[<TAB>subtitle]" starts a playlist, "T<TAB>path<TAB>title<TAB>artist<TAB>genre<TAB>bpm<TAB>seconds<TAB>cover" adds a track.
// The subtitle (plain mood) and cover (a cached thumbnail path) may be missing.
bool ParseHome(const std::string& utf8, Library& out);
bool LoadHomeFile(const std::wstring& path, Library& out);
std::map<std::wstring, std::wstring> LoadArtistMerges(const std::wstring& path);
std::string SerializeUserPlaylists(const Library& library);
bool SaveUserPlaylistsFile(const std::wstring& path, const Library& library);
bool SaveAddedSongsFile(const std::wstring& path, const std::vector<TrackItem>& tracks);
bool LoadAddedSongsFile(const std::wstring& path, std::vector<TrackItem>& out);
bool IsSupportedAudioFile(const std::wstring& path);
std::vector<std::wstring> CollectAudioFilesFromPaths(const std::vector<std::wstring>& paths);
TrackItem TrackFromPath(const std::wstring& path);
bool ParseLikes(const std::string& utf8, std::vector<std::wstring>& out);
bool LoadLikesFile(const std::wstring& path, std::vector<std::wstring>& out);
std::string SerializeLikes(const std::vector<std::wstring>& likes);
bool AtomicWriteBytes(const std::wstring& path, const std::string& data);
bool SetFlagFile(const std::wstring& path, bool present);  // false when the flag could not be written or removed
std::wstring SecondsText(double seconds);  // "90.800": seconds for an engine command line
bool AppendPlayLine(HANDLE file, const std::string& text, decltype(&WriteFile) write = WriteFile);
bool SaveLikesFile(const std::wstring& path, const std::vector<std::wstring>& likes);
std::string FormatLikeEvent(const std::wstring& songPath, int rating, long long at);
bool AppendLikeEventFile(const std::wstring& jsonlPath, const std::wstring& songPath, int rating, long long at);
std::string FormatOpenedEvent(const std::wstring& day, const std::wstring& name, const std::wstring& subtitle);
bool AppendOpenedEventFile(const std::wstring& jsonlPath, const std::wstring& day, const std::wstring& name, const std::wstring& subtitle);
bool ParseMusicDirs(const std::string& utf8, std::vector<std::wstring>& out);
bool LoadMusicDirsFile(const std::wstring& path, std::vector<std::wstring>& out);
std::string SerializeMusicDirs(const std::vector<std::wstring>& dirs);
bool SaveMusicDirsFile(const std::wstring& path, const std::vector<std::wstring>& dirs);
bool ParseLyricsOffsets(const std::string& utf8, std::vector<std::pair<std::wstring, double>>& out);
bool LoadLyricsOffsetsFile(const std::wstring& path, std::vector<std::pair<std::wstring, double>>& out);
std::string SerializeLyricsOffsets(const std::vector<std::pair<std::wstring, double>>& offsets);
bool SaveLyricsOffsetsFile(const std::wstring& path, const std::vector<std::pair<std::wstring, double>>& offsets);
std::wstring FormatLyricOffset(double seconds);

struct Rgb {
    int r, g, b;
};

struct CoverPair {
    Rgb light, dark;
};

CoverPair CoverFor(const std::wstring& name);

struct Theme {
    // "Late-night drive", see DESIGN.md: Ink, Night slate, Dusk, Bone, Mist, Ember, Soot, and Steel for the sound bars.
    Rgb bg{8, 13, 31}, surface{15, 23, 48}, surface2{24, 34, 74}, text{232, 228, 218}, subtext{154, 163, 181},
        accent{232, 118, 92}, accentText{26, 14, 11}, bars{111, 134, 166};
    int radius = 10;
};

// Reads the same theme.json the theme picker saves. Unknown or invalid values keep the defaults.
void ApplyThemeJson(const std::string& json, Theme& theme);
std::string ThemeJson(const Theme& theme);
// Sets the accent (target 0) or the background (target 1) from a hue 0-360, saturation 0-1 and brightness 0-1, and
// works out the colours that depend on it so text stays readable.
void PickThemeColor(Theme& theme, int target, const double hsv[3]);

struct LyricLine {
    int timeMs = 0;  // milliseconds from track start; unused for plain lyrics
    std::wstring text;
    double timeSeconds() const { return timeMs / 1000.0; }
};

struct LyricsData {
    bool plain = false;
    std::vector<LyricLine> lines;
};

// Standard LRC: [mm:ss.xx] (multiple tags per line), [offset:+/-ms], empty gaps > 8s kept as kLyricsGap (drawn as three dots that fill in before the singer returns).
constexpr const wchar_t* kLyricsGap = L"\u2022\u2022\u2022";
bool ParseLrc(const std::string& utf8, LyricsData& out);
bool ParsePlainLyrics(const std::string& utf8, LyricsData& out);
// Sources in order: song.lrc, song.txt, dataDir\lyrics\index.tsv.
bool ResolveLyricsForSong(const std::wstring& songPath, const std::wstring& dataDir, LyricsData& out);

enum class ShuffleMode { Off, On, Smart };

struct SleepTimerState {
    enum class Mode { Off, Countdown, EndOfTrack };
    Mode mode = Mode::Off;
    ULONGLONG endMs = 0;
    int minutes = 0;
};

std::wstring FormatSleepRemaining(const SleepTimerState& timer, ULONGLONG nowMs);
bool IsExcludedFromSmartShuffle(const TrackItem& track);
std::vector<TrackItem> ComputeSmartShufflePicks(const Library& library, const std::vector<std::wstring>& likes,
                                                const PlaylistItem& sourceList, int maxPicks = 30);

struct Action {
    enum Type {
        None,
        PlayTrack,
        PlayList,
        NewPlaylist,
        AddTrack,
        RemoveTrack,
        ReorderTrack,
        RenamePlaylist,
        ChoosePlaylistCover,
        RemovePlaylistCover,
        DeletePlaylist,
        ToggleDj,
        ActivateDj,
        AddToQueue,
        PlayNext,
        ToggleQueue,
        QueueReorder,
        QueueRemove,
        QueueClear,
        QueuePlay,
        LikeTrack,
        UnlikeTrack,
        Previous,
        Next,
        TogglePlay,
        ToggleShuffle,
        ToggleRepeat,
        ToggleNowView,
        ToggleLyrics,
        SetLyricsOffset,
        Seek,
        SetVolume,
        OpenList,
        ChangeProfilePicture,
        OpenSettings,
        ToggleCrossfade,
        ToggleEqualizer,
        ToggleAnimations,
        ToggleDiscord,
        ToggleVisualizer,
        ToggleOnline,
        AddMusicFolder,
        RemoveMusicFolder,
        ChangeSound,  // crossfade length, volume levelling, equalizer gains or start with Windows: see settings()
        ChangeTheme,  // the theme was edited: save it
        AddSongs,
        AddSongsFolder,
        SelectOutput,
        SetSleepTimer,
        SetSleepEndOfTrack,
        CancelSleepTimer,
        StartPhoneSync,
        LoadStats,
        RescanMusic,
        OpenMiniPlayer,
        RestoreMainWindow,
        ScrobbleConnect,     // path: the ListenBrainz user token
        ScrobbleSetOn,       // track: 1 on, 0 off
        ScrobbleDisconnect,
        OpenLink,            // path: an https page to open in the browser
    } type = None;
    int list = -1;
    int track = -1;
    int sourceList = -1;
    std::wstring path;
    double position = 0;
    float volume = 0;
};

struct NowPlaying {
    std::wstring path;
    std::wstring title;
    std::wstring artist;
    double position = 0;
    double duration = 0;
    int state = 0;
    float volume = 1.0f;
    bool shuffle = false;
    bool repeat = false, repeatOne = false;
    void CycleRepeat()  // off, the list, the one song
    {
        repeatOne = repeat && !repeatOne;
        repeat = repeatOne || !repeat;
    }
    ShuffleMode shuffleMode = ShuffleMode::Off;
    std::wstring levelNote;  // what volume levelling is doing to this song
};

struct DjState {
    bool enabled = false;
    bool speaking = false;
    double clock = 0;
    double level = 0;
    std::wstring caption;
    double captionAge = 0;
    bool setActive = false;
    bool ready = true;  // false while the DJ is still loading: its entries are grayed out and do nothing
    bool art = false;   // once the first song plays the DJ screen shows its album art, except while the DJ speaks
    bool warming = false;  // the DJ's models are loading after the first click; nothing is loaded before that
};

struct SettingsState {
    bool crossfade = false;
    bool equalizer = false;
    bool exclusive = false, exclusiveAvailable = false, exclusiveActive = false;
    bool animations = true;
    bool online = true;    // covers, lyrics and facts from the web
    bool discord = true;   // the "Listening to Midnight" Discord status
    bool visualizer = true;  // the moving bars and the Visualizer page
    bool dj = true;          // off in a copy given without the DJ (a no_dj file in the data folder)
    std::vector<std::wstring> musicDirs;
    bool ownPlayer = false;  // running with Midnight's own player, where Midnight controls the sound settings
    double crossfadeSeconds = 5.0;
    bool levelling = true;  // every song about equally loud
    int visualizerSync = 0;  // ms the bars are shifted later (+) or earlier (-); -60..120
    float preamp = 0;  // dB ahead of the equalizer
    bool dither = true;  // noise shaping of changed sound on 16 and 24-bit exclusive devices
    bool autoPreamp = true;  // turned down by the loudest boost so nothing clips
    std::array<float, 20> eqHz = midnight_audio::DefaultHz();  // where each point sits
    std::array<float, 20> eqQ = midnight_audio::DefaultQ();
    int eqCount = 10;  // points in use: the ten bands and any the listener added
    std::array<int, 20> eqType{};  // 0 peak, 1 low shelf, 2 high shelf
    std::array<float, 20> bands{};  // equalizer gains in dB, 31 Hz to 16 kHz
    bool startWithWindows = false;
};

// The page that syncs with the phone
struct PhoneSyncState {
    enum Step { Off, Starting, Ready, Done, Stopped, Failed } step = Off;
    std::wstring code;  // typed on the phone the first time
};

// ListenBrainz scrobbling, set up in Settings. The engine (scrobble.py) keeps the real settings; this is what the page shows.
struct ScrobbleState {
    enum Step { Idle, Working } step = Idle;  // Working: the token is being checked
    bool connected = false, on = false;
    std::wstring user;
    std::wstring error;
};

struct ListeningStats {
    enum Step { Loading, Ready, Failed } step = Loading;
    long long allPlays = 0, plays = 0, skips = 0, songs = 0;
    double minutes = 0;
    struct Row {
        std::wstring name;
        long long plays;
    };
    std::array<std::vector<Row>, 3> rankings;
};

bool ParseListeningStats(const std::string& tsv, ListeningStats& out);
// scrobble.py prints one line of JSON per call: these read its strings and booleans (a missing or other kind of value is empty/false)
std::wstring JsonStringField(const std::string& json, const char* key);
bool JsonBoolField(const std::string& json, const char* key, bool& out);
bool ParseScrobbleStatus(const std::string& json, ScrobbleState& out);  // sets connected, on, user and error; leaves step

struct DjLine {
    long long id = 0;
    std::wstring text;
    std::wstring path;
    std::wstring audio;
};

struct WavData {
    WORD channels = 0;
    DWORD sampleRate = 0;
    DWORD avgBytesPerSec = 0;
    WORD blockAlign = 0;
    WORD bitsPerSample = 0;
    std::vector<unsigned char> pcm;
    double durationSeconds() const {
        return avgBytesPerSec > 0 ? (double)pcm.size() / (double)avgBytesPerSec : 0.0;
    }
};

// The DJ only talks right as a song starts, never part-way through it.
constexpr double kDjTalkWindowSeconds = 4.0;
inline bool DjMayTalkAt(double positionSeconds)
{
    return positionSeconds >= 0.0 && positionSeconds <= kDjTalkWindowSeconds;
}

// Transition timing: plain fades and slides in 150-250 ms.
constexpr ULONGLONG kPageAnimMs = 200;
constexpr ULONGLONG kNowAnimMs = 200;
constexpr ULONGLONG kDjBgAnimMs = 250;
constexpr ULONGLONG kLyricsFadeAnimMs = 200;
constexpr double kLyricsLeadSeconds = 0.2;
constexpr double kLyricsOffsetStepSeconds = 0.5;
constexpr double kLyricsOffsetMaxSeconds = 30.0;
constexpr float kPageRisePixels = 10.0f;
inline float EaseOutCubic(float t)
{
    t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
    float u = 1.0f - t;
    return 1.0f - u * u * u;
}
// Progress 0..1 of a transition that started at startMs and lasts durationMs.
inline float AnimProgress(ULONGLONG startMs, ULONGLONG nowMs, ULONGLONG durationMs)
{
    if (nowMs <= startMs)
        return 0.0f;
    if (durationMs == 0 || nowMs - startMs >= durationMs)
        return 1.0f;
    return (float)(nowMs - startMs) / (float)durationMs;
}

// An intro made ahead (dj_next.json) is spoken at a song's start only if it is for that song and its voice is on disk.
inline bool UseReadyIntro(const DjLine& ready, const std::wstring& startingPath, bool audioExists)
{
    if (ready.audio.empty() || !audioExists || ready.path.size() != startingPath.size())
        return false;
    return CompareStringOrdinal(ready.path.c_str(), (int)ready.path.size(), startingPath.c_str(),
                                (int)startingPath.size(), TRUE) == CSTR_EQUAL;
}

// The ready intro for a song from the engine's stock index (dj_cache\ready.tsv: "path<TAB>audio<TAB>text" per line,
// UTF-8). The path match ignores case. False when the song has no ready intro.
bool FindReadyIntro(const std::string& tsv, const std::wstring& path, DjLine& out);

struct DjPrepTracker {
    static constexpr double kLeadSeconds = 600.0;
    void OnTrackStart(const std::wstring& path);
    void Reset();
    bool ShouldPrepare(double position, double duration);
    bool triggered() const { return triggered_; }
    const std::wstring& path() const { return path_; }

private:
    std::wstring path_;
    bool triggered_ = false;
};

struct DjBreakMachine {
    enum class Mode { Idle, Wav, Sapi, Caption };
    struct Effects {
        bool pausePlayer = false;
        bool resumePlayer = false;
        bool startWav = false;
        bool stopWav = false;
        bool startSapi = false;
        bool stopSapi = false;
        bool duck = false;
        bool unduck = false;
    };
    Effects BeginBreak(bool hasWav);
    Effects OnWavResult(bool started);
    Effects OnSapiResult(bool started);
    Effects Poll(bool wavDone, bool sapiDone, double captionAge, double fallbackDuration);
    Effects Cancel(bool allowResume);
    Mode mode() const { return mode_; }
    bool active() const { return mode_ != Mode::Idle; }
    bool paused_player() const { return false; }  // breaks never pause the music any more
    bool ducked() const { return ducked_; }

private:
    Mode mode_ = Mode::Idle;
    bool ducked_ = false;
};

// Music level under the DJ, as a share of the listener's volume (about 7 dB down: the song stays present).
constexpr float kDuckLevel = 0.45f;
// Volume during the fade back up after the DJ: eases out from `from` to `to` over `duration` seconds.
float FadeVolume(float from, float to, double elapsed, double duration);

struct DjIntroMachine {
    static constexpr double kWaitTimeoutSeconds = 8.0;
    static constexpr double kSpeechTimeoutSeconds = 25.0;
    enum class State { Idle, Waiting, Wav, Sapi };
    struct Effects {
        bool startDj = false;
        bool startWav = false;
        bool stopWav = false;
        bool startSapi = false;
        bool stopSapi = false;
        bool startPlayback = false;
    };
    Effects Begin(bool hasTrack);
    Effects OnLaunchResult(bool launched);
    Effects OnLineReady(bool hasWav);
    Effects OnWavResult(bool started);
    Effects OnSapiResult(bool started);
    Effects PollWait(double waitElapsed, bool processDone);
    Effects PollSpeech(bool wavDone, bool sapiDone, double speechElapsed = 0.0);
    Effects Cancel();
    State state() const { return state_; }
    bool active() const { return state_ != State::Idle; }

private:
    State state_ = State::Idle;
};

struct LayoutRects {
    RECT topBar{};
    RECT sidebar{};
    RECT main{};
    RECT rightPanel{};
    RECT nowBar{};
    RECT nowView{};     // aliases rightPanel when right panel is open
    RECT queuePanel{};  // aliases rightPanel when right panel is open
    bool sidebarCollapsed = false;
};

// Heading for Home's top row of most-played songs: changes once a day, stays the same all day.
std::wstring HomeRowTitle(int day);
LayoutRects ComputeLayout(int width, int height, bool rightPanelOpen = false, bool outputStrip = false,
                          bool sidebarCollapsed = false);
std::wstring FriendlyOutputName(const std::wstring& fullName);
bool IsHeadphonesOutput(const std::wstring& name);
bool IsDefaultSpeakersOutput(const std::wstring& fullName);
double SliderFraction(int x, const RECT& track);
bool EqualsPathIgnoreCase(const std::wstring& a, const std::wstring& b);
std::wstring MusicPathKey(const std::wstring& path);
// The command that starts the local DJ voice, or empty when its Python environment or script is missing.
std::wstring VoiceServerCommand(const std::wstring& engineDir, bool (*exists)(const std::wstring&));
std::wstring FindNextTrackPath(const std::vector<std::wstring>& tracks, int currentIndex, const std::wstring& currentPath, bool repeat = false);
bool SaveSquareProfilePng(const std::wstring& srcPath, const std::wstring& dstPath);
bool ParseDjLine(const std::string& json, long long lastId, DjLine& out);
// The id to treat as already seen when the DJ starts. A line already prepared for the first song (audio present) is
// left unseen, so it is spoken at once instead of waiting for a new one. A line at or below spokenId (the highest line already heard) is not repeated.
// True when the DJ can be started: no local voice to wait for, the engine marked the first intro ready, or it took too long.
bool DjReadyNow(bool voiceExpected, bool markerExists, double secondsSinceOpen);
long long DjSeenIdOnStart(bool haveLine, const DjLine& line, const std::wstring& firstSongPath, bool audioExists, long long spokenId, bool* ready);
bool ParseWavBytes(const std::string& bytes, WavData& out);
double DjWavLevel(const WavData& wav, size_t bytePos);
std::wstring BuildDjCommand(const std::wstring& songPath, const std::wstring& prevPath = L"");
std::string ReadFileBytes(const std::wstring& path);
std::wstring ReadFirstLine(const std::wstring& path);
size_t DjRevealCount(const std::wstring& caption, double captionAge);
double DjSynthesizeLevel(double clock);

struct VolumeDuck {
    bool Begin(float current, float* outDucked);
    bool Update(float target, float* outDucked);
    bool End(float* outRestore);
    bool active() const { return active_; }
    float saved() const { return saved_; }

private:
    bool active_ = false;
    float saved_ = 0;
};

class View {
public:
    enum class Page { Home, Search, Playlist, Liked, Dj, Settings, Album, Artist, Visualizer, PhoneSync, Stats };
    // What is being dragged on the Settings page, besides the equalizer points, which are numbered 0-19
    static constexpr int kDragFade = 100, kDragSync = 101, kDragPreamp = 102, kDragWidth = 103;
    static constexpr int kDragColor = 104;  // the colour wheel, and the one after it the brightness slider
    enum class RightPanel { None, NowPlaying, Queue, Connect };
    enum class LibraryFilter { All, Playlists, Albums, Artists, Mixes };
    enum class LibrarySort { Recents, Alphabetical };
    static constexpr int kLikedList = -2;
    static constexpr int kAlbumList = -3;
    static constexpr int kArtistList = -4;

    View();

    Library library;
    Theme theme;

    void SetQuery(const std::wstring& query);
    void SetLibrary(Library next);
    void LibraryChanged();
    void SetArtistMerges(std::map<std::wstring, std::wstring> merges);
    // The engine's artists.tsv: facts and an intro for "About the artist". Read again when the engine rewrites it.
    void SetArtistInfoPath(const std::wstring& path) { artist_info_path_ = path; }
    struct ArtistAbout {
        std::wstring facts, intro, source;
    };
    const ArtistAbout* AboutArtist(const std::wstring& artist);
    void ClearBrowseTileCache();
    unsigned browse_tile_builds() const { return browse_tile_builds_; }
    void SetLikes(std::vector<std::wstring> likes);
    void SetProfileImage(const std::wstring& path);
    void ReleaseArt() { art_.reset(); }
    void InvalidateArt(const std::wstring& path);
    void SetUserName(const std::wstring& name);
    std::wstring DefaultAvatarLetter() const;
    const std::wstring& profile_image() const { return profile_image_; }
    bool IsLiked(const std::wstring& path) const;
    const std::vector<std::wstring>& likes() const { return likes_; }
    const PlaylistItem* ResolvePlaylist(int listIndex, PlaylistItem* scratch) const;
    std::function<bool(TrackItem&)> readAlbumTags;
    void RefreshAlbumTags();
    struct PlaylistBuilds {
        unsigned album = 0, artist = 0, liked = 0, smartPreview = 0;
    };
    PlaylistBuilds playlist_builds() const { return playlist_builds_; }
    int LibraryListIndex() const;
    int EnsureLibraryList();
    int AddTracksToPlaylist(int listIndex, const std::vector<TrackItem>& tracks);
    void OpenPlaylistPage(int listIndex);
    void OpenArtistPage(const std::wstring& artist);
    void OpenAlbumPage(const std::wstring& album, const std::wstring& artist = L"");

    bool SetDj(const DjState& state);
    bool SetNowPlaying(const NowPlaying& state);
    bool SetSettings(const SettingsState& state);
    bool SetOutputs(const std::wstring& current, const std::vector<std::wstring>& outputs);
    const std::wstring& current_output() const { return current_output_; }
    const std::vector<std::wstring>& outputs() const { return outputs_; }
    bool connect_open() const { return right_panel_ == RightPanel::Connect; }
    bool device_popover_open() const { return connect_open(); }
    bool ShowOutputStrip() const { return !current_output_.empty() && !IsDefaultSpeakersOutput(current_output_); }
    std::wstring output_strip_text() const;
    std::wstring device_current_friendly() const;
    std::vector<std::wstring> device_other_friendly() const;
    const SettingsState& settings() const { return settings_; }
    void SetLyricsDir(const std::wstring& dir);
    void SetLyricsOffsets(std::vector<std::pair<std::wstring, double>> offsets);
    const std::vector<std::pair<std::wstring, double>>& lyrics_offsets() const { return lyrics_offsets_; }
    double lyric_offset() const { return lyrics_offset_; }
    std::wstring lyric_offset_label() const { return FormatLyricOffset(lyrics_offset_); }
    double live_lyric_position() const { return LiveLyricPosition(); }
    bool RefreshLyrics();
    bool NeedsLyricsPoll() const;
    bool NeedsLyricsLiveTimer() const;
    bool has_lyrics() const { return lyrics_has_; }
    bool lyrics_open() const { return lyrics_open_; }
    const LyricsData& lyrics() const { return lyrics_; }
    int active_lyric_line() const { return ActiveLyricLine(LiveLyricPosition()); }
    int lyrics_scroll() const { return lyrics_scroll_; }
    int lyric_line_alpha(size_t index) const;
    bool lyrics_fade_animating() const { return lyrics_fade_anim_; }
    const RECT& lyrics_btn_rect() const { return lyrics_btn_rect_; }
    const RECT& lyrics_panel_rect() const { return lyrics_panel_rect_; }
    const RECT& lyrics_close_rect() const { return lyrics_close_rect_; }
    const RECT& lyrics_area_rect() const { return lyrics_area_rect_; }
    const RECT& lyrics_earlier_rect() const { return lyrics_earlier_rect_; }
    const RECT& lyrics_later_rect() const { return lyrics_later_rect_; }
    const RECT& lyrics_offset_rect() const { return lyrics_offset_rect_; }
    const std::vector<RECT>& lyrics_line_rects() const { return lyrics_line_rects_; }
    ShuffleMode shuffle_mode() const { return now_.shuffleMode; }
    const std::vector<TrackItem>& smart_picks() const { return smart_picks_; }
    std::vector<QueueItem> PlaylistDisplayTracks(int listIndex) const;
    void RefreshSmartPicks(int listIndex);
    void ClearSmartPicks();
    // Removes a user playlist and moves every saved list index past it down by one
    void DeletePlaylist(int listIndex);
    // Up to 10 songs to add to a user playlist ("Recommended songs"), cached until the library or the Refresh page changes
    const std::vector<TrackItem>& PlaylistSuggestions(int listIndex);
    void SetPlayingListIndex(int listIndex);
    int playing_list_index() const { return playing_list_index_; }
    const SleepTimerState& sleep_timer() const { return sleep_; }
    bool sleep_active() const { return sleep_.mode != SleepTimerState::Mode::Off; }
    bool sleep_menu_open() const { return sleep_menu_open_; }
    std::wstring sleep_remaining_text() const;
    bool ConsumeSleepFired();
    void ClearSleepTimer();
    bool queue_open() const { return right_panel_ == RightPanel::Queue; }
    void SetQueue(const std::wstring& listName, std::vector<QueueItem> nextInQueue, std::vector<QueueItem> nextFromList);
    const std::wstring& queue_list_name() const { return queue_list_name_; }
    const std::vector<QueueItem>& queue_next() const { return queue_next_; }
    const std::vector<QueueItem>& queue_upcoming() const { return queue_upcoming_; }
    bool renaming() const { return renaming_list_ >= 0; }
    int renaming_list() const { return renaming_list_; }
    const std::wstring& rename_draft() const { return rename_draft_; }
    void StartRename(int listIndex);
    bool TypeRenameChar(wchar_t ch, Action* action);
    bool RenameClear(Action* action = nullptr);
    bool RenamePaste(const std::wstring& text);
    void SetPlaylistCover(int listIndex, const std::wstring& coverPath);
    // Draws the whole view into dc and records what can be clicked.
    void Paint(HDC dc, int width, int height);
    static constexpr int kMiniPlayerWidth = 352;
    static constexpr int kMiniPlayerHeight = 112;
    void PaintMiniPlayer(HDC dc, int width, int height, POINT mouse);
    Action MiniPlayerHit(POINT point) const;
    void SetMiniPlayerOpen(bool open);
    bool mini_player_open() const { return mini_player_open_; }
    // Navigates when a navigation item was hit; returns the action for anything the host handles. Returns true when a repaint is needed.
    bool Click(int x, int y, Action* action);
    bool DoubleClick(int x, int y, Action* action);
    bool RightClick(int x, int y);
    bool KeyDown(WORD key, Action* action);
    bool MouseMove(int x, int y, Action* action = nullptr);
    bool MouseUp(int x, int y, Action* action);
    bool Wheel(int delta);

    bool can_go_back() const { return !back_.empty(); }
    bool can_go_forward() const { return !forward_.empty(); }
    const std::wstring& query() const { return query_; }
    // The token box in Settings has the typing after a click on it; the token is drawn as dots
    bool scrobble_field_focused() const { return scrobble_focus_ != 0; }
    bool TypeScrobbleChar(wchar_t ch);
    bool ScrobblePaste(const std::wstring& text);
    bool ClearScrobbleField();
    void ScrobbleLoggedIn(const std::wstring& user);  // clears the typed token
    const std::wstring& scrobble_token() const { return scrobble_token_; }
    const RECT& scrobble_token_rect() const { return scrobble_token_rect_; }
    const RECT& scrobble_login_rect() const { return scrobble_login_rect_; }
    const RECT& scrobble_toggle_rect() const { return scrobble_toggle_rect_; }
    const RECT& scrobble_note_rect() const { return scrobble_note_rect_; }
    bool search_focused() const { return search_focused_; }  // typing goes to the search box only after a click on it
    // Adds the song under the mouse to the queue, or else the selected one
    bool QueueSong(Action* action);
    Page page() const { return page_; }
    bool side_view_open() const { return page_ == Page::Visualizer && side_view_ != SideView::None; }
    RightPanel right_panel() const { return right_panel_; }
    int current_list() const { return list_; }
    const std::wstring& current_artist() const { return current_artist_; }
    const std::wstring& current_album() const { return current_album_; }
    int content_height() const { return content_height_; }
    int scroll() const { return scroll_; }
    int view_height() const { return view_height_; }
    const RECT& scrollbar_rect() const { return scrollbar_main_rect_; }  // the strip along the page's right edge, empty when it fits
    int selected_list() const { return selected_list_; }
    int selected_track() const { return selected_track_; }
    bool menu_open() const { return menu_.open; }
    bool submenu_open() const { return menu_.open && menu_.submenuOpen; }
    const RECT& menu_rect() const { return menu_.mainRect; }
    const RECT& submenu_rect() const { return menu_.subRect; }
    const DjState& dj() const { return dj_; }
    const NowPlaying& now_playing() const { return now_; }
    const RECT& top_bar_rect() const { return top_bar_; }
    const RECT& menu_btn_rect() const { return menu_btn_rect_; }
    const RECT& back_btn_rect() const { return back_btn_rect_; }
    const RECT& forward_btn_rect() const { return forward_btn_rect_; }
    const RECT& sidebar_rect() const { return sidebar_; }
    const RECT& main_rect() const { return main_; }
    const RECT& now_view_rect() const { return now_view_rect_; }
    const RECT& now_view_btn_rect() const { return now_view_btn_rect_; }
    const RECT& now_view_close_rect() const { return now_view_close_rect_; }
    const RECT& now_view_heart_rect() const { return now_view_heart_rect_; }
    const RECT& now_view_about_rect() const { return now_view_about_rect_; }
    const RECT& now_view_next_queue_rect() const { return now_view_next_queue_rect_; }
    const RECT& now_view_open_queue_rect() const { return now_view_open_queue_rect_; }
    const RECT& home_btn_rect() const { return home_btn_rect_; }
    const RECT& browse_btn_rect() const { return browse_btn_rect_; }
    bool library_collapsed() const { return library_collapsed_; }
    bool effective_library_collapsed() const { return effective_library_collapsed_; }
    void SetLibraryCollapsed(bool collapsed) { library_collapsed_ = collapsed; }
    LibraryFilter library_filter() const { return library_filter_; }
    LibrarySort library_sort() const { return library_sort_; }
    bool library_search_open() const { return library_search_open_; }
    const std::wstring& library_query() const { return library_query_; }
    bool TypeLibraryChar(wchar_t ch);
    bool ClearLibrarySearch();
    bool IsListSaved(int listIndex) const;
    int expanded_shelf() const { return expanded_shelf_; }
    const RECT& library_create_rect() const { return library_create_rect_; }
    const RECT& library_sort_rect() const { return library_sort_rect_; }
    const RECT& library_search_btn_rect() const { return library_search_btn_rect_; }
    const RECT& library_liked_rect() const { return library_liked_rect_; }
    const RECT& library_songs_rect() const { return library_songs_rect_; }
    const std::vector<RECT>& library_chip_rects() const { return library_chip_rects_; }
    const std::vector<RECT>& library_row_rects() const { return library_row_rects_; }
    const std::vector<RECT>& shortcut_tile_rects() const { return shortcut_tile_rects_; }
    const std::vector<RECT>& home_show_all_rects() const { return home_show_all_rects_; }
    const RECT& playlist_play_rect() const { return playlist_play_rect_; }
    const RECT& playlist_shuffle_rect() const { return playlist_shuffle_rect_; }
    const RECT& playlist_save_rect() const { return playlist_save_rect_; }
    const RECT& playlist_more_rect() const { return playlist_more_rect_; }
    const RECT& queue_btn_rect() const { return queue_btn_rect_; }
    const RECT& queue_panel_rect() const { return queue_panel_rect_; }
    const RECT& queue_clear_rect() const { return queue_clear_rect_; }
    const std::vector<RECT>& queue_next_rects() const { return queue_next_rects_; }
    const std::vector<RECT>& queue_next_remove_rects() const { return queue_next_remove_rects_; }
    const std::vector<RECT>& queue_upcoming_rects() const { return queue_upcoming_rects_; }
    const RECT& sleep_btn_rect() const { return sleep_btn_rect_; }
    const std::vector<RECT>& sleep_item_rects() const { return sleep_item_rects_; }
    const RECT& playlist_title_rect() const { return playlist_title_rect_; }
    float rename_caret_x() const { return rename_caret_x_; }
    const RECT& playlist_cover_rect() const { return playlist_cover_rect_; }
    const std::vector<RECT>& track_row_rects() const { return track_row_rects_; }
    const std::vector<RECT>& track_heart_rects() const { return track_heart_rects_; }
    const std::vector<RECT>& queued_mark_rects() const { return queued_mark_rects_; }
    // Opening it at start-up (from the saved flag) is not animated.
    void SetNowViewOpen(bool open)
    {
        if (open)
            right_panel_ = RightPanel::NowPlaying;
        else if (right_panel_ == RightPanel::NowPlaying)
            right_panel_ = RightPanel::None;
        now_target_ = (right_panel_ != RightPanel::None);
        now_amount_ = now_target_ ? 1.0f : 0.0f;
        now_anim_ = false;
    }
    bool now_view_open() const { return right_panel_ == RightPanel::NowPlaying; }

    // Screens ease in instead of snapping: plain fade and subtle slide.
    // Advance() steps the transitions and returns true while one is running (the host then repaints on a fast timer).
    bool Advance();
    bool Animating() const { return page_anim_ || now_anim_ || lyrics_scroll_anim_ || lyrics_fade_anim_ || lyrics_open_anim_ || dj_bg_anim_; }
    float band_level(int band) const { return BandLevel(band); }  // test hook: how high a band's bar would stand, 0..1
    // Test hooks: animations can be switched off, and the clock replaced.
    static bool animations_enabled;
    static ULONGLONG (*clock)();
    const RECT& dj_btn_rect() const { return dj_btn_rect_; }
    const RECT& dj_back_rect() const { return dj_back_rect_; }
    const RECT& dj_next_rect() const { return dj_next_rect_; }
    const RECT& dj_off_rect() const { return dj_off_rect_; }
    const RECT& now_bar_rect() const { return now_bar_rect_; }
    const RECT& heart_btn_rect() const { return heart_btn_rect_; }
    const RECT& device_btn_rect() const { return device_btn_rect_; }
    const RECT& output_strip_rect() const { return output_strip_rect_; }
    const RECT& connect_panel_rect() const { return connect_panel_rect_; }
    const RECT& connect_close_rect() const { return connect_close_rect_; }
    const RECT& device_popover_rect() const { return connect_panel_rect_; }
    const std::vector<RECT>& device_item_rects() const { return device_item_rects_; }
    const RECT& shuffle_rect() const { return shuffle_rect_; }
    const RECT& prev_rect() const { return prev_rect_; }
    const RECT& play_rect() const { return play_rect_; }
    const RECT& next_rect() const { return next_rect_; }
    const RECT& repeat_rect() const { return repeat_rect_; }
    const RECT& seek_rect() const { return seek_rect_; }
    const RECT& volume_rect() const { return volume_rect_; }
    const RECT& search_rect() const { return search_rect_; }
    const RECT& stats_btn_rect() const { return stats_btn_rect_; }
    const std::array<RECT, 4>& stats_tab_rects() const { return stats_tab_rects_; }
    const RECT& stats_empty_rect() const { return stats_empty_rect_; }
    int stats_period() const { return stats_period_; }
    ListeningStats stats;
    const RECT& search_caret_rect() const { return search_caret_rect_; }
    const RECT& avatar_rect() const { return avatar_rect_; }
    const RECT& setting_crossfade_rect() const { return setting_crossfade_rect_; }
    const RECT& setting_equalizer_rect() const { return setting_equalizer_rect_; }
    const RECT& setting_exclusive_rect() const { return setting_exclusive_rect_; }
    const RECT& setting_dj_rect() const { return setting_dj_rect_; }
    const RECT& setting_animations_rect() const { return setting_animations_rect_; }
    const RECT& setting_online_rect() const { return setting_online_rect_; }
    const RECT& setting_discord_rect() const { return setting_discord_rect_; }
    const RECT& setting_visualizer_rect() const { return setting_visualizer_rect_; }
    const RECT& setting_add_folder_rect() const { return setting_add_folder_rect_; }
    const RECT& setting_fade_rect() const { return setting_fade_rect_; }
    const RECT& setting_sync_rect() const { return setting_sync_rect_; }
    const RECT& setting_tab_rect(int tab) const { return setting_tab_rects_[tab]; }
    const RECT& setting_dither_rect() const { return setting_dither_rect_; }
    const RECT& setting_eq_graph_rect() const { return setting_eq_graph_rect_; }
    const RECT& setting_color_rect(int part) const { return setting_color_rects_[part]; }  // 0 wheel, 1 brightness
    const RECT& setting_color_target_rect(int target) const { return setting_color_target_rects_[target]; }
    const RECT& setting_color_reset_rect() const { return setting_color_reset_rect_; }
    const RECT& setting_width_rect() const { return setting_width_rect_; }
    const RECT& setting_remove_rect() const { return setting_remove_rect_; }
    const RECT& setting_band_rect(int band) const { return setting_band_rects_[band]; }
    const std::vector<RECT>& setting_remove_folder_rects() const { return setting_remove_folder_rects_; }
    using Spectrum = std::array<float, 32>;
    // Takes the sound heard now; the bars jump up with it and sink back. True while they move.
    // seconds is the time since the last call, so the bars sink at the same speed however often they are updated.
    bool SetSpectrum(const Spectrum& levels, double seconds = 1.0 / 30);
    // Draws only the bars, over the picture Paint made, so they can move without drawing everything again
    void PaintSpectrum(HDC dc) const;
    // Where to draw the Visualizer page's picture, rows bottom first; null on any other page. PaintSpectrum shows it.
    uint32_t* PictureBuffer(int& width, int& height);
    // Draws Midnight's own picture there: a tunnel of rings that turns, changes colour and kicks on the song's beat.
    void DrawTunnel();
    const RECT& spectrum_left_rect() const { return spectrum_rects_[0]; }
    const RECT& spectrum_right_rect() const { return spectrum_rects_[1]; }
    const RECT& spectrum_page_rect() const { return spectrum_rects_[2]; }
    PhoneSyncState phone_sync;
    ScrobbleState scrobble;
    const RECT& phone_sync_btn_rect() const { return phone_sync_btn_rect_; }
    const RECT& phone_sync_action_rect() const { return phone_sync_action_rect_; }
    const RECT& add_songs_rect() const { return add_songs_rect_; }
    const RECT& add_folder_rect() const { return add_folder_rect_; }
    const RECT& home_add_rect() const { return home_add_rect_; }
    bool scanning = false;  // a scan asked for from Home's menu is running
    bool dragging() const { return drag_ != Drag::None; }
    bool dragging_seek() const { return drag_ == Drag::Seek; }
    bool dragging_volume() const { return drag_ == Drag::Volume; }
    bool dragging_playlist_row() const { return drag_ == Drag::PlaylistRow; }
    bool dragging_queue_row() const { return drag_ == Drag::QueueRow; }

private:
    enum class Nav {
        Home,
        Search,
        ClearSearch,
        Back,
        Forward,
        AppMenu,
        OpenList,
        Liked,
        NewPlaylist,
        AddTrack,
        RemoveTrack,
        ToggleTrackLike,
        OpenDj,
        ActivateDj,
        DeactivateDj,
        ToggleDj,
        ToggleShuffle,
        ToggleRepeat,
        ToggleNowView,
        ToggleQueue,
        OpenQueueFromNowView,
        CloseRightPanel,
        OpenMiniPlayer,
        QueueRemove,
        QueueClear,
        QueueSelect,
        ToggleSleepMenu,
        ToggleLyrics,
        LyricsEarlier,
        LyricsLater,
        LyricsResetOffset,
        SeekLyric,
        SelectRow,
        Seek,
        SetVolume,
        ProfileMenu,
        OpenPhoneSync,
        SelectStatsPeriod,
        FocusScrobbleToken,
        ScrobbleConnect,
        ScrobbleSetOn,
        ScrobbleDisconnect,
        OpenScrobbleTokenPage,
        ToggleCrossfade,
        ToggleEqualizer,
        ToggleExclusive,
        ToggleAnimations,
        ToggleDiscord,
        ToggleVisualizer,
        ToggleOnline,
        AddMusicFolder,
        RemoveMusicFolder,
        DragSetting,
        EqualizerPreset,
        ToggleStartWithWindows,
        ToggleLevelling,
        ToggleAutoPreamp,
        ToggleDither,
        SettingsTab,
        ColorTarget,
        ResetColors,
        CycleEqShape,
        AddEqPoint,
        RemoveEqPoint,
        OpenLibrary,
        AddSongs,
        AddSongsFolder,
        HomeAddMenu,
        ToggleConnectPanel,
        SelectConnectDevice,
        ToggleBarLike,
        RenamePlaylistTitle,
        ChoosePlaylistCover,
        Browse,
        ToggleLibraryCollapse,
        FilterLibrary,
        CycleLibrarySort,
        ToggleLibrarySearch,
        CloseSideView,
        OpenArtist,
        OpenAlbum,
        ToggleShowAllShelf,
        ToggleSaveList,
        OpenPlaylistMenu,
        AddSuggestion,
        RefreshSuggestions,
    };
    enum class Drag { None, Seek, Volume, PlaylistRow, QueueRow, Setting, Scrollbar };
    // A scroll bar drawn this frame: its clickable strip, the area it scrolls, and the scroll position it moves
    struct ScrollBar {
        RECT strip, area;
        int* scroll;
        int content, view;
    };
    bool DragScrollbar(int y);
    enum class MenuKind { Track, Profile, App, QueueRow, UserPlaylist, ListOptions, HomeAdd };
    enum class MenuCmd {
        None,
        Play,
        AddToQueue,
        PlayNext,
        ToggleLike,
        AddToPlaylistSubmenu,
        GoToArtist,
        RemoveFromPlaylist,
        AddToPlaylist,
        NewPlaylistWithTrack,
        ChangeProfilePicture,
        OpenSettings,
        OpenVisualizer,
        OpenStats,
        NewPlaylist,
        AddSongs,
        AddSongsFolder,
        ToggleDj,
        QueuePlay,
        QueueRemove,
        RenamePlaylist,
        ChoosePlaylistCover,
        RemovePlaylistCover,
        ListPlay,
        ListToggleSave,
        DeletePlaylist,
        Rescan,
    };
    struct Hit {
        RECT rect;
        bool navigates;
        Nav nav;
        Action action;
        bool scrolls;
    };
    bool ClickMenu(POINT p, Action* action);
    bool ClickSleepMenu(POINT p, Action* action);
    bool ClickHit(const Hit& hit, int x, int y, Action* action);

    struct RowHit {
        RECT rect;
        int list;
        int track;
        TrackItem item;
    };
    struct QueueRowHit {
        RECT rect{};
        int section = 0;  // 0 = Next in queue, 1 = Next from list
        int index = -1;
        QueueItem item;
    };
    struct SidebarListHit {
        RECT rect{};
        int list = -1;
    };
    struct LibraryEntry {
        enum class Kind { Liked, Dj, UserPlaylist, LibrarySongs, Mix, Album, Artist };
        Kind kind = Kind::UserPlaylist;
        int listIndex = -1;
        std::wstring name;
        std::wstring subtitle;
        std::wstring artist;
        std::wstring album;
        std::vector<std::wstring> arts;
        bool roundCover = false;
        bool isPlaying = false;
    };
    std::vector<LibraryEntry> BuildLibraryEntries() const;   // cached: rebuilt only when what it shows changes
    std::vector<LibraryEntry> BuildLibraryEntriesFresh() const;
    mutable std::vector<LibraryEntry> library_entries_cache_;
    mutable size_t library_entries_sig_ = 0;
    mutable bool library_entries_valid_ = false;
    struct AlbumEntry {
        std::wstring name, artist, cover;
        bool matches = false;
    };
    std::vector<AlbumEntry> CollectAlbums(
        const std::function<bool(const std::wstring&, const std::wstring&)>& matches) const;
    struct ArtistEntry {
        std::wstring name, cover;
        bool matches = false;
    };
    std::vector<ArtistEntry> CollectArtists(const std::function<bool(const std::wstring&)>& matches) const;
    std::wstring ArtistKey(const std::wstring& artist) const;
    std::map<std::wstring, std::wstring> artist_merges_;
    std::wstring artist_info_path_;
    std::map<std::wstring, ArtistAbout> artist_about_;
    long long artist_about_stamp_ = 0;
    void ToggleSaveList(int listIndex);
    struct SleepOption {
        RECT rect{};
        int minutes = 0;  // >0 = preset, -1 = end of track, -2 = turn off
        std::wstring label;
        bool enabled = true;
        bool active = false;
    };
    struct MenuHit {
        RECT rect{};
        MenuCmd cmd = MenuCmd::None;
        int list = -1;
        bool enabled = true;
        bool separatorBefore = false;
        bool checked = false;
        bool hasSubmenu = false;
        std::wstring label;
    };
    struct MenuState {
        bool open = false;
        bool submenuOpen = false;
        MenuKind kind = MenuKind::Track;
        int list = -1;
        int track = -1;
        TrackItem item;
        int x = 0;
        int y = 0;
        RECT mainRect{};
        RECT subRect{};
        std::vector<MenuHit> mainItems;
        std::vector<MenuHit> subItems;
    };

    struct NavState {
        Page page = Page::Home;
        int list = -1;
        std::wstring artist;
        std::wstring album;
    };
    void Go(Page page, int list, const std::wstring& artist = L"", const std::wstring& album = L"");
    void GoBack();
    void GoForward();
    void OpenRightPanel(RightPanel panel);
    void ToggleRightPanel(RightPanel panel);
    void CloseRightPanel();
    void ToggleLyricsPage();
    void SeekToLyric(double seconds, Action* action);
    void StepLyricsScroll(ULONGLONG now);
    void StepLyricsFade(ULONGLONG now);
    int TargetLyricAlpha(size_t index, int active) const;
    void EnsureLyricsLoaded(bool force);
    double LiveLyricPosition() const;
    double LookupLyricOffset(const std::wstring& path) const;
    bool NudgeLyricOffset(double deltaSeconds, Action* action);
    bool ResetLyricOffset(Action* action);
    int ActiveLyricLine(double positionSeconds) const;
    int LyricsTargetScroll() const;
    void MoveLists(const std::vector<int>& moved);
    void ClearSelection();
    void CloseMenu();
    void LayoutMenu();
    void LayoutConnectItems();
    void CloseSleepMenu();
    void LayoutSleepMenu();
    void StepSleepTimer(ULONGLONG now);
    bool CommitRename(Action* action);
    void CancelRename();
    void CancelRowDrag();
    int FindLikeIndex(const std::wstring& path) const;
    void ToggleLikePath(const std::wstring& path, int list, int track, Action* action);
    bool ToggleBarLike(Action* action);
    struct CachedPlaylist {
        unsigned version = 0;
        std::wstring artist;
        PlaylistItem list;
    };
    const PlaylistItem& LikedPlaylist() const;
    const PlaylistItem& ArtistPlaylist(const std::wstring& artist, CachedPlaylist& cache) const;
    const PlaylistItem& AlbumPlaylist() const;
    int DjListIndex() const;
    int ActiveUserList() const;
    std::wstring NextUserPlaylistName() const;
    int CreateUserPlaylist();
    bool HasTrack(int listIndex, const std::wstring& path) const;
    std::wstring FindTrackArt(const std::wstring& path) const;

    Page page_ = Page::Home;
    int list_ = -1;
    std::wstring current_artist_;
    std::wstring current_album_;
    RightPanel right_panel_ = RightPanel::None;
    int active_user_list_ = -1;
    int selected_list_ = -1;
    int selected_track_ = -1;
    std::wstring selected_path_;
    std::vector<NavState> back_;
    std::vector<NavState> forward_;
    std::wstring query_;
    std::vector<std::wstring> likes_;
    std::vector<ScrollBar> scrollbars_;
    int* drag_scroll_ = nullptr;  // the position the held scroll bar moves
    int drag_grab_ = 0;           // how far below the thumb's top the pointer took hold
    RECT scrollbar_main_rect_{};
    int scroll_ = 0;
    int content_height_ = 0;
    int view_height_ = 0;
    int sidebar_scroll_ = 0;
    int sidebar_content_height_ = 0;
    int sidebar_view_height_ = 0;
    // On the Visualizer page a playlist or a search shows inside the library panel instead of leaving the page
    enum class SideView { None, List, Search };
    SideView side_view_ = SideView::None;
    int side_list_ = -1;  // a library list index, or kLikedList
    int side_scroll_ = 0;
    int side_content_height_ = 0;
    POINT mouse_{-1, -1};
    std::vector<Hit> hits_;
    std::vector<RowHit> row_hits_;
    std::vector<QueueRowHit> queue_row_hits_;
    std::vector<SidebarListHit> sidebar_list_hits_;
    MenuState menu_;
    RECT top_bar_{};
    RECT menu_btn_rect_{};
    RECT back_btn_rect_{};
    RECT forward_btn_rect_{};
    RECT main_{};
    RECT sidebar_{};
    RECT home_btn_rect_{};
    RECT search_clear_rect_{};
    RECT browse_btn_rect_{};
    bool library_collapsed_ = false;
    bool effective_library_collapsed_ = false;
    LibraryFilter library_filter_ = LibraryFilter::All;
    LibrarySort library_sort_ = LibrarySort::Recents;
    bool library_search_open_ = false;
    bool search_focused_ = false;
    int scrobble_focus_ = 0;
    std::wstring scrobble_token_;
    RECT scrobble_token_rect_{}, scrobble_login_rect_{}, scrobble_toggle_rect_{}, scrobble_note_rect_{};
    std::wstring library_query_;
    int expanded_shelf_ = -1;  // -1 = none, 0..3 = shelf index expanded via Show all
    std::vector<std::wstring> unsaved_lists_;
    RECT library_create_rect_{};
    RECT library_sort_rect_{};
    RECT library_search_btn_rect_{};
    RECT library_liked_rect_{};
    RECT library_songs_rect_{};
    std::vector<RECT> library_chip_rects_;
    std::vector<RECT> library_row_rects_;
    std::vector<RECT> shortcut_tile_rects_;
    std::vector<RECT> home_show_all_rects_;
    RECT playlist_play_rect_{};
    RECT playlist_shuffle_rect_{};
    RECT playlist_save_rect_{};
    RECT playlist_more_rect_{};
    RECT dj_btn_rect_{};
    RECT dj_back_rect_{};
    RECT dj_next_rect_{};
    RECT dj_off_rect_{};
    RECT now_bar_rect_{};
    RECT right_panel_rect_{};
    RECT now_view_rect_{};
    RECT now_view_btn_rect_{};
    RECT now_view_close_rect_{};
    bool mini_player_open_ = false;
    struct MiniPlayerBuffer;
    std::shared_ptr<MiniPlayerBuffer> mini_player_buffer_;
    RECT now_view_heart_rect_{};
    RECT now_view_about_rect_{};
    RECT now_view_next_queue_rect_{};
    RECT now_view_open_queue_rect_{};
    int now_view_scroll_ = 0;
    int now_view_content_height_ = 0;
    int now_view_view_height_ = 0;
    // Transitions
    void TrackTransitions();
    float PageEase() const;  // 0..1, 1 when no page transition is running
    Page anim_page_ = Page::Home;
    int anim_list_ = -1;
    std::wstring anim_artist_;
    std::wstring anim_album_;
    bool page_anim_ = false;
    ULONGLONG page_anim_start_ = 0;
    bool now_target_ = false;
    bool now_anim_ = false;
    float now_amount_ = 0.0f;  // 0 = closed, 1 = open
    float now_from_ = 0.0f;
    ULONGLONG now_anim_start_ = 0;
    void StepDjBg(ULONGLONG now);
    bool dj_bg_init_ = false;
    bool dj_bg_anim_ = false;
    ULONGLONG dj_bg_anim_start_ = 0;
    Rgb dj_bg_from_top_{};
    Rgb dj_bg_from_mid_{};
    Rgb dj_bg_cur_top_{};
    Rgb dj_bg_cur_mid_{};
    Rgb dj_bg_target_top_{};
    Rgb dj_bg_target_mid_{};
    RECT heart_btn_rect_{};
    RECT shuffle_rect_{};
    RECT prev_rect_{};
    RECT play_rect_{};
    RECT next_rect_{};
    RECT repeat_rect_{};
    RECT seek_rect_{};
    RECT volume_rect_{};
    RECT search_rect_{};
    RECT stats_btn_rect_{}, stats_empty_rect_{};
    std::array<RECT, 4> stats_tab_rects_{};
    int stats_period_ = 0;
    RECT search_caret_rect_{};
    RECT avatar_rect_{};
    RECT setting_crossfade_rect_{};
    RECT setting_equalizer_rect_{};
    RECT setting_preamp_rect_{};
    RECT setting_color_rects_[2]{}, setting_color_target_rects_[2]{}, setting_color_reset_rect_{};
    int color_target_ = 0;  // 0 accent, 1 background
    double color_hsv_[3]{};  // kept beside the colour, so a grey or black keeps its hue on the sliders
    void SyncColorSliders();
    RECT setting_width_rect_{}, setting_eq_graph_rect_{}, setting_dither_rect_{}, setting_tab_rects_[2]{};
    int settings_tab_ = 0;  // 0 General, 1 DSP
    double EqDb(int y) const;  // the dB at this height of the graph
    float EqGainFor(int point, double db) const;  // the gain that puts this point's dot at that height
    int eq_selected_ = 0;   // the equalizer point the width and shape controls act on
    int eq_press_x_ = 0;    // where a drag of it began; -100000 once it has moved sideways
    RECT setting_exclusive_rect_{};
    RECT setting_dj_rect_{};
    RECT setting_animations_rect_{};
    RECT setting_discord_rect_{};
    RECT setting_visualizer_rect_{};
    RECT setting_online_rect_{};
    RECT setting_add_folder_rect_{};
    RECT setting_fade_rect_{};
    RECT setting_sync_rect_{};
    RECT setting_band_rects_[20]{};
    RECT setting_remove_rect_{};
    int drag_setting_ = -1;  // the slider being dragged: an equalizer point (0-19) or one of the kDrag values
    bool SetDraggedSetting(int x, int y);
    std::vector<RECT> setting_remove_folder_rects_;
    RECT add_songs_rect_{};
    RECT add_folder_rect_{};
    RECT home_add_rect_{};
    std::wstring user_name_;
    std::wstring profile_image_;
    SettingsState settings_;
    int last_width_ = 0;
    int last_height_ = 0;
    DjState dj_;
    NowPlaying now_;
    Drag drag_ = Drag::None;
    friend struct Painter;

    static constexpr ULONGLONG kLyricsScrollAnimMs = 200;
    static constexpr ULONGLONG kLyricsManualPauseMs = 4000;
    std::wstring lyrics_dir_;
    std::wstring lyrics_loaded_path_;
    bool lyrics_has_ = false;
    LyricsData lyrics_;
    std::shared_ptr<struct LyricsCache> lyrics_cache_;
    bool lyrics_open_ = false;
    bool lyrics_open_anim_ = false;  // the full-screen lyrics fading in
    ULONGLONG lyrics_open_anim_start_ = 0;
    RECT lyrics_btn_rect_{};
    RECT lyrics_panel_rect_{};
    RECT lyrics_close_rect_{};
    RECT lyrics_area_rect_{};
    RECT lyrics_earlier_rect_{};
    RECT lyrics_later_rect_{};
    RECT lyrics_offset_rect_{};
    std::vector<RECT> lyrics_line_rects_;
    ULONGLONG lyrics_pos_tick_ = 0;
    std::vector<std::pair<std::wstring, double>> lyrics_offsets_;
    double lyrics_offset_ = 0.0;
    int lyrics_scroll_ = 0;
    float lyrics_scroll_f_ = 0.0f;
    int lyrics_scroll_from_ = 0;
    int lyrics_scroll_target_ = 0;
    bool lyrics_scroll_anim_ = false;
    bool lyrics_scroll_jumped_ = false;
    ULONGLONG lyrics_scroll_anim_start_ = 0;
    ULONGLONG lyrics_manual_until_ = 0;
    bool lyrics_snap_follow_ = false;
    int lyrics_content_height_ = 0;
    int lyrics_view_height_ = 0;
    unsigned lyrics_version_ = 0;
    unsigned lyrics_layout_version_ = 0;
    int lyrics_layout_width_ = 0;
    bool lyrics_layout_dirty_ = true;
    std::vector<int> lyrics_line_tops_;
    std::vector<int> lyrics_line_heights_;
    std::vector<float> lyrics_line_alpha_;
    std::vector<float> lyrics_line_from_;
    std::vector<float> lyrics_line_target_;
    bool lyrics_fade_init_ = false;
    bool lyrics_fade_anim_ = false;
    bool lyrics_fade_jumped_ = false;
    int lyrics_fade_active_ = -2;
    ULONGLONG lyrics_fade_start_ = 0;

    unsigned browse_tile_builds_ = 0;
    std::shared_ptr<struct ArtCache> art_;  // loaded cover images, created on first use

    struct DeviceItem {
        RECT rect{};
        std::wstring full;
        std::wstring friendly;
        std::wstring driver;
        bool headphones = false;
    };
    std::wstring current_output_;
    std::vector<std::wstring> outputs_;
    RECT device_btn_rect_{};
    RECT output_strip_rect_{};
    RECT connect_panel_rect_{};
    RECT connect_close_rect_{};
    RECT device_list_rect_{};
    int device_scroll_ = 0;
    int device_content_height_ = 0;
    int device_view_height_ = 0;
    DeviceItem device_current_item_;
    std::vector<DeviceItem> device_items_;
    std::vector<RECT> device_item_rects_;

    SleepTimerState sleep_;
    bool sleep_fired_ = false;
    int sleep_last_second_ = -1;
    bool sleep_menu_open_ = false;
    RECT sleep_btn_rect_{};
    RECT sleep_menu_rect_{};
    std::vector<SleepOption> sleep_options_;
    std::vector<RECT> sleep_item_rects_;

    std::vector<TrackItem> smart_picks_;
    int smart_list_index_ = -1;
    int playing_list_index_ = -1;
    unsigned library_version_ = 1;
    mutable CachedPlaylist liked_playlist_, artist_playlist_, now_artist_playlist_, album_playlist_;
    mutable std::wstring album_playlist_name_;
    mutable std::map<std::wstring, std::pair<unsigned, unsigned>> album_tags_;
    mutable PlaylistBuilds playlist_builds_;
    mutable std::vector<TrackItem> smart_preview_picks_;
    mutable int smart_preview_list_ = -1;
    mutable unsigned smart_preview_version_ = 0;
    std::vector<TrackItem> suggestions_;
    int suggest_list_ = -1;
    unsigned suggest_version_ = 0;
    int suggest_page_ = 0;
    unsigned smart_version_ = 0;

    std::wstring queue_list_name_;
    std::vector<QueueItem> queue_next_;
    std::vector<QueueItem> queue_upcoming_;
    int queue_scroll_ = 0;
    int queue_content_height_ = 0;
    int queue_view_height_ = 0;
    RECT queue_btn_rect_{};
    RECT queue_panel_rect_{};
    RECT queue_clear_rect_{};
    std::vector<RECT> queue_next_rects_;
    std::vector<RECT> queue_next_remove_rects_;
    std::vector<RECT> queue_upcoming_rects_;
    bool queue_drag_armed_ = false;
    int queue_drag_section_ = 0;
    int queue_drag_from_ = -1;
    int queue_drag_to_ = -1;
    int queue_drag_start_y_ = 0;
    int queue_drag_y_ = 0;

    int renaming_list_ = -1;
    std::wstring rename_draft_;
    RECT playlist_title_rect_{};
    float rename_caret_x_ = 0.0f;
    RECT playlist_cover_rect_{};
    RECT playlist_header_rect_{};
    std::vector<RECT> track_row_rects_;
    std::vector<RECT> track_heart_rects_;
    std::vector<RECT> queued_mark_rects_;
    void DrawSpectrum(HDC dc, int which) const;
    std::vector<uint32_t> picture_;  // the Visualizer page's picture
    int picture_width_ = 0, picture_height_ = 0;
    double beat_ = 0.0;        // seconds the Visualizer has been drawn, for its slow turn
    ULONGLONG beat_tick_ = 0;  // when the picture was last drawn
    float BandLevel(int band) const;
    float BandGain(int from, int to) const;
    Spectrum spectrum_band_peak_{};  // each band's own loudest recent level, forgotten over a few seconds
    Spectrum spectrum_{}, spectrum_caps_{};  // the bars, and the caps they throw up
    Spectrum spectrum_avg_{};                // what each band has been sitting at: a hit is how far it is above that
    float spectrum_peak_ = 0.0f;           // the loudest recent bar, which the small bars are stretched to reach the top with
    RECT spectrum_rects_[3]{};  // left and right of the seek bar, and the Visualizer page
    RECT seek_thumb_rect_{};    // the bars leave the seek bar's knob free
    RECT phone_sync_btn_rect_{}, phone_sync_action_rect_{};
    bool row_drag_armed_ = false;
    int row_drag_list_ = -1;
    int row_drag_from_ = -1;
    int row_drag_to_ = -1;
    int row_drag_start_y_ = 0;
    int row_drag_y_ = 0;
};

struct GdiplusScope {
    GdiplusScope();
    ~GdiplusScope();
    ULONG_PTR token = 0;
};
