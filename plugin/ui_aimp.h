#pragma once
#include "discord_presence.h"
#include "ui_view.h"
#include "app_service.h"

#include <memory>
#include <set>

#include "apiActions.h"
#include "apiCore.h"
#include "apiGUI.h"
#include "apiMenu.h"
#include "apiMessages.h"
#include "apiPlayer.h"
#include "apiPlaylists.h"

class WavPlayer;

// The Midnight window inside AIMP: a native AIMP form with a paint box that draws the View.
class HomeWindow : public IAIMPActionEvent,
                   public IAIMPUIFormEvents,
                   public IAIMPUIDrawEvents,
                   public IAIMPUIMouseEvents,
                   public IAIMPUIMouseWheelEvents,
                   public IAIMPUIKeyboardEvents {
public:
    HomeWindow();
    ~HomeWindow();
    // Adds the "Midnight" item to AIMP's main menu. Returns false when AIMP lacks a service we need.
    bool Install(IAIMPCore* core, IAIMPServicePlayer* player, const std::wstring& dataDir);
    void Uninstall();
    void Open();
    // Opens the window once AIMP has finished loading and minimizes AIMP's main window, unless no_autostart exists.
    void AutoOpen();
    void SyncPlayer();
    void SyncOutputs();
    void SyncQueue();
    void RefreshImportedTags();
    void OnTrackStart(const std::wstring& path);
    void OnStreamEnd(int flags);
    void OnPlaybackStopped();
    std::wstring ResolveNextSongPath(const std::wstring& currentPath) const;
    void StartPrepDj(const std::wstring& songPath, const std::wstring& prevPath);

    HRESULT WINAPI QueryInterface(REFIID id, LPVOID* object) override;
    ULONG WINAPI AddRef() override { return 1; }
    ULONG WINAPI Release() override { return 1; }

    void WINAPI OnExecute(IUnknown*) override { Open(); }

    void WINAPI OnActivated(IAIMPUIForm*) override {}
    void WINAPI OnDeactivated(IAIMPUIForm*) override {}
    void WINAPI OnCreated(IAIMPUIForm*) override {}
    void WINAPI OnDestroyed(IAIMPUIForm*) override { Teardown(false); }
    // Closing the window with its X quits AIMP.
    void WINAPI OnCloseQuery(IAIMPUIForm*, BOOL* canClose) override;
    void WINAPI OnLocalize(IAIMPUIForm*) override {}
    void WINAPI OnShortCut(IAIMPUIForm*, WORD, WORD, BOOL*) override {}

    void WINAPI OnDraw(IUnknown* sender, HCANVAS canvas, const RECT r) override;
    void WINAPI OnMouseDoubleClick(IUnknown* sender, TAIMPUIMouseButton button, int x, int y, WORD modifiers) override;
    void WINAPI OnMouseDown(IUnknown* sender, TAIMPUIMouseButton button, int x, int y, WORD modifiers) override;
    void WINAPI OnMouseLeave(IUnknown* sender) override;
    void WINAPI OnMouseMove(IUnknown* sender, int x, int y, WORD modifiers) override;
    void WINAPI OnMouseUp(IUnknown* sender, TAIMPUIMouseButton button, int x, int y, WORD modifiers) override;
    BOOL WINAPI OnMouseWheel(IUnknown* sender, int delta, int x, int y, WORD modifiers) override;
    void WINAPI OnEnter(IUnknown*) override {}
    void WINAPI OnExit(IUnknown*) override {}
    void WINAPI OnKeyDown(IUnknown* sender, WORD* key, WORD modifiers) override;
    void WINAPI OnKeyPress(IUnknown* sender, WCHAR* key) override;
    void WINAPI OnKeyUp(IUnknown*, WORD*, WORD) override {}

private:
    static void CALLBACK DjTimerProc(HWND, UINT, UINT_PTR, DWORD);
    IAIMPString* MakeString(const std::wstring& text);
    void Log(const char* what, HRESULT result);
    void Reload();
    bool SavePlaylists();
    bool QuestionOpen();
    void StepSpectrum();
    void DrawVisuals();
    void CloseVisuals();
    void StartPhoneSync();
    void CheckPhoneSync();
    void StopPhoneSync();
    void MergePhoneSync();
    void CloseOpenMutex();
    void Perform(const Action& action);
    void QueueTrack(const std::wstring& path, bool playNext);
    void Enqueue(IAIMPPlaylist* playlist, const std::wstring& path, int insertIn, bool first);
    void Unqueue(IAIMPPlaylistQueue* queue, IAIMPPlaylistItem* item);
    std::vector<IAIMPPlaylistItem*> QueuedItems() const;
    std::vector<int> UnqueuedFrom(IAIMPPlaylist* playlist, int first) const;
    IAIMPPlaylist* FindOwnPlaylist(IAIMPString* name) const;
    IAIMPPlaylist* CreateOwnPlaylist(IAIMPString* name);
    IAIMPPlaylist* PreparePlaylist(const PlaylistItem& list);
    void ApplySmartShuffle(int listIndex, IAIMPPlaylist* target = nullptr);
    void RestoreSmartShuffle();
    bool IsSmartRecommendedPath(const std::wstring& path) const;
    TrackItem TrackFromPlaylistItem(IAIMPPlaylistItem* item) const;
    IAIMPPlaylist* ActiveOrPlayingPlaylist(int* outPlayingIndex) const;
    void StartSleepFadeOut();
    bool AppendMusicDir(const std::wstring& folder);
    void ImportMediaPaths(const std::vector<std::wstring>& rawPaths, int targetListIndex);
    std::set<std::wstring> importedTagPaths_;
    void InstallFormDropTarget();
    void UninstallFormDropTarget();
    void OnDropFiles(HDROP hDrop);
    static LRESULT CALLBACK FormWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK MiniPlayerWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    void OpenMiniPlayer();
    void CloseMiniPlayer(bool restore);
    void Repaint();
    void StartEngineSync();
    void CheckEngineSync();
    void StartVoiceServer();
    void StartDjPrewarm();
    void StartLyricsFetch(const std::wstring& path);
    void ToCanvas(int& x, int& y) const;
    void LogClick(int x, int y);
    void UpdatePresence(const NowPlaying& np, const std::wstring& album);
    bool DiscordWanted() const;
    bool VoiceAvailable();
    bool WarmUpDj();
    void ReleaseDjModels();
    void UpdateDjReady(ULONGLONG now);
    HRESULT PlayFromTop(IAIMPPlaylist* playlist);
    void FadeVolumeBack();
    void StepVolumeFade(ULONGLONG now);
    void FocusForm();
    void MinimizeAimpMainWindow();
    void Teardown(bool release);
    void OnDjTimer();
    void StartDjTimer();
    void StopDjTimer();
    void TriggerDjLine(const DjLine& line);
    void ApplyEffects(const DjBreakMachine::Effects& e);
    void CancelBreak(bool allowResume);
    void DuckVolume();
    void RestoreVolume();
    void WriteDjOff(bool off);
    void SetDjSetMode(bool active, const std::vector<TrackItem>& tracks = {});
    void ActivateDj(int listIndex);
    void DeactivateDj(bool allowResume);
    bool LaunchDjProcess(const std::wstring& songPath, const std::wstring& prevPath, bool adoptIfSamePath, bool replaceExisting);
    void CloseDjProcess(bool terminate);
    bool LaunchIntroDj(const std::wstring& songPath, const std::wstring& prevPath = L"");
    void ApplyIntroEffects(const DjIntroMachine::Effects& e, const DjLine* line = nullptr);
    void StartPendingDjPlayback();
    void CancelIntro(bool allowResume);
    void FinishIntroAndPlay();
    void TriggerDjNext();
    void SendNextTrack(bool resumeOnStart);
    void DisableShuffleForDj();
    void RestoreShuffle();
    void RecordOpenedList(int listIndex);
    std::wstring CurrentTrackPath() const;
    bool IsRepeatEnabled() const;
    bool IsCurrentPlaylistDj(const std::wstring& path) const;
    bool IsInDjSet(const std::wstring& path) const;

    IAIMPUIForm* form_ = nullptr;
    IAIMPCore* core_ = nullptr;
    IAIMPServicePlayer* player_ = nullptr;
    IAIMPServiceUI* ui_ = nullptr;
    IMidnightApp* app_ = nullptr;  // only when Midnight runs as its own app
    IAIMPServiceMessageDispatcher* dispatcher_ = nullptr;
    bool quitting_ = false;
    IAIMPServicePlaylistManager* playlists_ = nullptr;
    IAIMPUIPaintBox* paint_ = nullptr;
    IAIMPMenuItem* menu_ = nullptr;
    std::wstring dir_;
    std::unique_ptr<GdiplusScope> gdiplus_;
    View view_;
    HWND miniPlayer_ = nullptr;
    bool open_ = false;
    std::unique_ptr<WavPlayer> wav_;
    DjBreakMachine breakMachine_;
    DjIntroMachine introMachine_;
    HANDLE djProcess_ = nullptr;
    HANDLE syncProcess_ = nullptr;  // the engine's scan: when it ends, home.tsv has the new songs' tags and covers
    bool syncAgain_ = false;        // songs were added while a scan was running: scan once more after it
    std::wstring djProcessPath_;
    bool introProcessOwned_ = false;
    IAIMPPlaylist* pendingDjPlaylist_ = nullptr;
    std::vector<IAIMPPlaylistItem*> queuedCopies_;  // playlist entries that are only there to be queued
    std::wstring djPlaylistId_;
    std::wstring introTrackPath_;
    std::wstring suppressedIntroPath_;
    ULONGLONG introStartTick_ = 0;
    ULONGLONG introSpeechStartTick_ = 0;
    bool pausedForIntro_ = false;
    bool resumeOnNextTrackStart_ = false;
    bool preparingDj_ = false;
    bool startingDjPlayback_ = false;
    bool hasSavedShuffle_ = false;
    bool savedShuffle_ = false;
    bool forcingShuffleOff_ = false;
    bool restoringShuffle_ = false;
    bool setMode_ = false;
    std::vector<std::wstring> djSetTracks_;
    DjState dj_;
    VolumeDuck duck_;
    static constexpr double kFadeSeconds = 0.8;
    static constexpr double kSleepFadeSeconds = 3.0;
    bool volumeFading_ = false;
    double fadeDuration_ = kFadeSeconds;
    bool sleepPauseAfterFade_ = false;
    float sleepSavedVol_ = 1.0f;
    bool sleepEndOfTrack_ = false;
    bool manualTrackChange_ = false;
    float fadeFrom_ = 0.0f;
    float fadeTo_ = 0.0f;
    ULONGLONG fadeStartTick_ = 0;
    bool smartShuffle_ = false;
    IAIMPPlaylist* smartPlaylist_ = nullptr;  // the one Smart Shuffle rearranged: only that one is put back
    bool playlistsRead_ = false;
    bool likesRead_ = false;
    HANDLE openMutex_ = nullptr;
    std::vector<std::wstring> smartBasePaths_;
    std::vector<std::wstring> smartAddedPaths_;
    long long lastLineId_ = 0;
    ULONGLONG syncTick_ = 0;
    ULONGLONG introPollTick_ = 0;
    ULONGLONG openTick_ = 0;
    ULONGLONG readyCheckTick_ = 0;
    bool voiceExpected_ = false;
    bool warmStarted_ = false;
    bool pendingActivate_ = false;
    UINT_PTR djTimerId_ = 0;
    ULONGLONG spectrumTick_ = 0;
    bool animFast_ = false;  // a screen transition is running, so the timer ticks at 60 Hz
    bool spectrumLive_ = false;  // the visualizer's bars are moving
    // midnight_visuals.dll (projectM), loaded the first time the Visualizer page shows
    void* visuals_ = nullptr;
    bool visualsTried_ = false;
    int (*visualsFrame_)(void*, const float*, int, int, int, unsigned int*) = nullptr;
    void (*visualsDestroy_)(void*) = nullptr;
    HANDLE phoneProcess_ = nullptr, phoneInput_ = nullptr, phoneOutput_ = nullptr;  // the engine's phone sync server
    std::string phoneText_;      // what it has printed
    ULONGLONG phoneTick_ = 0;
    bool lyricsLive_ = false;  // synced lyrics are visible and playing, so position interpolates at 20 Hz
    ULONGLONG djStartTick_ = 0;
    ULONGLONG djLastTick_ = 0;
    ULONGLONG djLastPollTick_ = 0;
    ULONGLONG lyricsPollTick_ = 0;
    static constexpr ULONGLONG kOutputPollMs = 3500;
    ULONGLONG outputPollTick_ = 0;
    bool outputsLogged_ = false;
    std::wstring loggedCurrentOutput_;
    std::vector<std::wstring> loggedOutputs_;
    float loggedScale_ = 0;  // the canvas scale and DPI last written to ui.log
    int loggedDpi_ = 0;
    int clicksLogged_ = 0;
    std::unique_ptr<discord::Presence> presence_;   // the "Listening to Midnight" Discord status, when switched on
    std::wstring presenceCoverPath_;                // the song the cover link below belongs to
    std::string presenceCover_;
    ULONGLONG presenceCoverTick_ = 0, presenceTrackTick_ = 0;
    ULONGLONG lastSeekTick_ = 0;
    HWND dropHwnd_ = nullptr;
    WNDPROC prevWndProc_ = nullptr;
};
