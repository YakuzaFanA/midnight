#define NOMINMAX
#include <windows.h>
#include <shlobj.h>
#include <cmath>
#include <ctime>
#include <fstream>
#include <locale>
#include <sstream>
#include <string>

#include "ui_text.h"
#include "data_dir.h"
#include "heard_time.h"
#include "host_api.h"
#include "ui_host.h"

namespace {

struct Track {
    std::wstring path, title, artist, album, genre;
    int bpm = 0;
    double duration = 0;
    double start = 0;
    long long startedAt = 0;
    bool open = false;
};

class Session {
public:
    bool Initialize(midnight::AppHost* host)
    {
        if (!host)
            return false;
        player_ = host->Player();
        if (!player_) {
            Finalize();
            return false;
        }
        directory_ = DataDirectory();
        if (!directory_.empty())
            SHCreateDirectoryExW(nullptr, directory_.c_str(), nullptr);
        if (!window_.Install(host, directory_)) {
            Finalize();
            return false;
        }
        host_ = host;
        host_->SetEventHandler([this](midnight::PlayerEvent event, int param) { OnEvent(event, param); });
        return true;
    }

    void Open() { window_.Open(); }

    void Finalize()
    {
        window_.Uninstall();
        Finish();
        if (host_) {
            host_->SetEventHandler(nullptr);
            host_ = nullptr;
        }
        player_ = nullptr;
    }

    void OnEvent(midnight::PlayerEvent event, int param)
    {
        if (!player_)
            return;
        using midnight::PlayerEvent;
        if (event == PlayerEvent::StreamStart || event == PlayerEvent::StreamStartSubtrack) {
            bool subtrack = event == PlayerEvent::StreamStartSubtrack;
            Finish();
            Begin(subtrack);
            if (!subtrack && track_.open && !track_.path.empty()) {
                djPrep_.OnTrackStart(track_.path);
                window_.OnTrackStart(track_.path);
            } else {
                djPrep_.Reset();
            }
            window_.SyncPlayer();
            if (!subtrack)
                window_.SyncQueue();
        } else if (event == PlayerEvent::PositionTick) {
            const double position = player_->Position();
            heard_.Tick(position);
            double dur = track_.duration;
            double playerDur = player_->Duration();
            if (std::isfinite(playerDur) && playerDur > 0.0)
                dur = playerDur;
            // Linux can start a song before anything knows its length: take it once the player does
            if (track_.open && track_.duration <= 0 && dur > 0)
                track_.duration = (int)std::lround(dur);
            if (track_.open && djPrep_.ShouldPrepare(position, dur)) {
                std::wstring nextPath = window_.ResolveNextSongPath(track_.path);
                if (!nextPath.empty())
                    window_.StartPrepDj(nextPath, track_.path);
            }
            window_.SyncPlayer();
        } else if (event == PlayerEvent::StreamEnd) {
            Finish();
            djPrep_.Reset();
            window_.OnStreamEnd(param);
            window_.SyncPlayer();
        } else if (event == PlayerEvent::StateChanged) {
            if (param == (int)midnight::PlayerState::Stopped) {
                djPrep_.Reset();
                window_.OnPlaybackStopped();
            }
            window_.SyncPlayer();
        } else if (event == PlayerEvent::TrackInfoChanged || event == PlayerEvent::QueueChanged ||
                   event == PlayerEvent::Seeked) {
            if (event == PlayerEvent::Seeked)
                heard_.Seek(player_->Position());
            window_.SyncPlayer();
            if (event == PlayerEvent::TrackInfoChanged)
                window_.RefreshImportedTags();
            if (event == PlayerEvent::QueueChanged)
                window_.SyncQueue();
        }
    }

private:
    // A radio station changing its song keeps the stream running, so the new song starts counting from the current position.
    void Begin(bool subtrack)
    {
        TrackItem info;
        if (!player_->CurrentTrackInfo(info))
            return;
        track_ = Track();
        track_.path = info.path;
        track_.title = info.title;
        track_.artist = info.artist;
        track_.album = info.album;
        track_.genre = info.genre;
        track_.bpm = info.bpm;
        track_.duration = info.duration;
        track_.open = true;
        track_.start = subtrack ? player_->Position() : 0.0;
        track_.startedAt = time(nullptr);
        heard_.Reset(track_.start);
    }

    void Finish()
    {
        if (!track_.open)
            return;
        track_.open = false;
        if (directory_.empty())
            return;
        auto finite = [](double value) { return std::isfinite(value) ? value : 0.0; };
        heard_.ReachedEnd(track_.duration);  // a 20 s song heard to its end is not a skip at 19.8 s
        const double played = heard_.seconds();
        std::ostringstream line;
        line.imbue(std::locale::classic());
        line << "{\"at\":" << (long long)time(nullptr) << ",\"path\":" << JsonString(track_.path)
             << ",\"title\":" << JsonString(track_.title) << ",\"artist\":" << JsonString(track_.artist)
             << ",\"album\":" << JsonString(track_.album) << ",\"genre\":" << JsonString(track_.genre)
             << ",\"bpm\":" << track_.bpm << ",\"duration\":" << finite(track_.duration)
             << ",\"listened\":" << played << "}\n";
        std::string text = line.str();
        // Append access: phone sync can be adding its plays at the same moment, and neither may overwrite the other
        HANDLE file = CreateFileW((directory_ + L"\\plays.jsonl").c_str(), FILE_APPEND_DATA,
                                  FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_ALWAYS,
                                  FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE)
            return;
        const bool saved = AppendPlayLine(file, text);
        CloseHandle(file);
        if (saved)
            window_.ScrobbleListen(track_.path, played, track_.startedAt);
    }

    HomeWindow window_;
    midnight::AppHost* host_ = nullptr;
    midnight::PlayerHost* player_ = nullptr;
    std::wstring directory_;
    Track track_;
    HeardTime heard_;
    DjPrepTracker djPrep_;
};

Session g_session;

}  // namespace

bool StartMidnight(midnight::AppHost* host)
{
    return g_session.Initialize(host);
}

void OpenMidnight()
{
    g_session.Open();
}

void StopMidnight()
{
    g_session.Finalize();
}
