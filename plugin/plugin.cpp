#define NOMINMAX
#include <windows.h>
#include <shlobj.h>
#include <algorithm>
#include <cmath>
#include <ctime>
#include <fstream>
#include <locale>
#include <sstream>
#include <string>

#include "ui_text.h"
#include "apiCore.h"
#include "apiFileManager.h"
#include "apiMessages.h"
#include "apiPlayer.h"
#include "apiPlugin.h"
#include "data_dir.h"
#include "ui_aimp.h"

namespace {

const UINT kAutoOpenDelayMs = 50;

std::wstring GetString(IAIMPPropertyList* list, int id)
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

struct Track {
    std::wstring path, title, artist, album, genre;
    int bpm = 0;
    double duration = 0;
    double start = 0;
    bool open = false;
};

class Plugin;
void CALLBACK AutoOpenTimer(HWND, UINT, UINT_PTR, DWORD);

class Hook : public IAIMPMessageHook {
public:
    explicit Hook(Plugin* owner) : owner_(owner) {}
    HRESULT WINAPI QueryInterface(REFIID id, LPVOID* object) override
    {
        if (!object)
            return E_POINTER;
        if (id == IID_IUnknown || id == IID_IAIMPMessageHook) {
            *object = this;
            return S_OK;
        }
        *object = nullptr;
        return E_NOINTERFACE;
    }
    ULONG WINAPI AddRef() override { return 1; }
    ULONG WINAPI Release() override { return 1; }
    void WINAPI CoreMessage(LongWord message, int param1, void* param2, HRESULT* result) override;

private:
    Plugin* owner_;
};

class Plugin : public IAIMPPlugin {
public:
    Plugin() : hook_(this) {}

    HRESULT WINAPI QueryInterface(REFIID id, LPVOID* object) override
    {
        if (!object)
            return E_POINTER;
        if (id == IID_IUnknown) {
            *object = this;
            return S_OK;
        }
        *object = nullptr;
        return E_NOINTERFACE;
    }
    ULONG WINAPI AddRef() override { return 1; }
    ULONG WINAPI Release() override { return 1; }

    TChar* WINAPI InfoGet(int index) override
    {
        switch (index) {
        case AIMP_PLUGIN_INFO_NAME: return const_cast<TChar*>(L"Midnight Taste Recorder");
        case AIMP_PLUGIN_INFO_AUTHOR: return const_cast<TChar*>(L"Midnight");
        case AIMP_PLUGIN_INFO_SHORT_DESCRIPTION: return const_cast<TChar*>(L"Records what you play and skip for the taste engine");
        default: return nullptr;
        }
    }
    LongWord WINAPI InfoGetCategories() override { return AIMP_PLUGIN_CATEGORY_ADDONS; }

    HRESULT WINAPI Initialize(IAIMPCore* core) override
    {
        if (!core)
            return E_INVALIDARG;
        if (FAILED(core->QueryInterface(IID_IAIMPServiceMessageDispatcher, (void**)&dispatcher_)) ||
            FAILED(core->QueryInterface(IID_IAIMPServicePlayer, (void**)&player_))) {
            Finalize();
            return E_FAIL;
        }
        directory_ = DataDirectory();
        if (!directory_.empty())
            SHCreateDirectoryExW(nullptr, directory_.c_str(), nullptr);
        window_.Install(core, player_, directory_);
        HRESULT hooked = dispatcher_->Hook(&hook_);
        if (hooked != S_OK)
            Finalize();
        return hooked;
    }

    HRESULT WINAPI Finalize() override
    {
        if (autoOpenTimerId_) {
            KillTimer(nullptr, autoOpenTimerId_);
            autoOpenTimerId_ = 0;
        }
        window_.Uninstall();
        Finish();
        if (dispatcher_) {
            dispatcher_->Unhook(&hook_);
            dispatcher_->Release();
            dispatcher_ = nullptr;
        }
        if (player_) {
            player_->Release();
            player_ = nullptr;
        }
        return S_OK;
    }

    void WINAPI SystemNotification(int, IUnknown*) override {}

    void AutoOpen()
    {
        autoOpenTimerId_ = 0;
        window_.AutoOpen();
    }

    void OnMessage(LongWord message, int param1)
    {
        if (message == AIMP_MSG_EVENT_LOADED && !autoOpenTimerId_)
            autoOpenTimerId_ = SetTimer(nullptr, 0, kAutoOpenDelayMs, AutoOpenTimer);
        if (!player_)
            return;
        if (message == AIMP_MSG_EVENT_STREAM_START || message == AIMP_MSG_EVENT_STREAM_START_SUBTRACK) {
            Finish();
            Begin(message == AIMP_MSG_EVENT_STREAM_START_SUBTRACK);
            if (message == AIMP_MSG_EVENT_STREAM_START && track_.open && !track_.path.empty()) {
                djPrep_.OnTrackStart(track_.path);
                window_.OnTrackStart(track_.path);
            } else {
                djPrep_.Reset();
            }
            window_.SyncPlayer();
            if (message == AIMP_MSG_EVENT_STREAM_START)
                window_.SyncQueue();
        } else if (message == AIMP_MSG_EVENT_PLAYER_UPDATE_POSITION || message == AIMP_MSG_EVENT_PLAYER_UPDATE_POSITION_HR) {
            double now = 0;
            if (SUCCEEDED(player_->GetPosition(&now)))
                position_ = now;
            double dur = track_.duration;
            double playerDur = 0;
            if (SUCCEEDED(player_->GetDuration(&playerDur)) && std::isfinite(playerDur) && playerDur > 0.0)
                dur = playerDur;
            if (track_.open && djPrep_.ShouldPrepare(position_, dur)) {
                std::wstring nextPath = window_.ResolveNextSongPath(track_.path);
                if (!nextPath.empty())
                    window_.StartPrepDj(nextPath, track_.path);
            }
            window_.SyncPlayer();
        } else if (message == AIMP_MSG_EVENT_STREAM_END) {
            Finish();
            djPrep_.Reset();
            window_.OnStreamEnd(param1);
            window_.SyncPlayer();
        } else if (message == AIMP_MSG_EVENT_PLAYER_STATE) {
            if (param1 == AIMP_PLAYER_STATE_STOPPED) {
                djPrep_.Reset();
                window_.OnPlaybackStopped();
            }
            window_.SyncPlayer();
        } else if (message == AIMP_MSG_EVENT_PLAYING_FILE_INFO || message == AIMP_MSG_EVENT_OPTIONS ||
                   message == AIMP_MSG_EVENT_PLAYBACK_QUEUE ||
                   (message == AIMP_MSG_EVENT_PROPERTY_VALUE &&
                    (param1 == AIMP_MSG_PROPERTY_VOLUME || param1 == AIMP_MSG_PROPERTY_PLAYER_POSITION ||
                     param1 == AIMP_MSG_PROPERTY_SHUFFLE || param1 == AIMP_MSG_PROPERTY_REPEAT ||
                     param1 == AIMP_MSG_PROPERTY_CROSSMIXING || param1 == AIMP_MSG_PROPERTY_EQUALIZER))) {
            window_.SyncPlayer();
            if (message == AIMP_MSG_EVENT_PLAYING_FILE_INFO)
                window_.RefreshImportedTags();
            if (message == AIMP_MSG_EVENT_OPTIONS)
                window_.SyncOutputs();
            if (message == AIMP_MSG_EVENT_PLAYBACK_QUEUE)
                window_.SyncQueue();
        }
    }

private:
    // A radio station changing its song keeps the stream running, so the new song starts counting from the current position.
    void Begin(bool subtrack)
    {
        IAIMPFileInfo* info = nullptr;
        if (FAILED(player_->GetInfo(&info)) || !info)
            return;
        track_ = Track();
        track_.path = GetString(info, AIMP_FILEINFO_PROPID_FILENAME);
        if (track_.path.empty())
            track_.path = GetString(info, AIMP_FILEINFO_PROPID_URL);
        track_.title = GetString(info, AIMP_FILEINFO_PROPID_TITLE);
        track_.artist = GetString(info, AIMP_FILEINFO_PROPID_ARTIST);
        track_.album = GetString(info, AIMP_FILEINFO_PROPID_ALBUM);
        track_.genre = GetString(info, AIMP_FILEINFO_PROPID_GENRE);
        int bpm = 0;
        double duration = 0;
        if (SUCCEEDED(info->GetValueAsInt32(AIMP_FILEINFO_PROPID_BPM, &bpm)))
            track_.bpm = bpm;
        if (SUCCEEDED(info->GetValueAsFloat(AIMP_FILEINFO_PROPID_DURATION, &duration)))
            track_.duration = duration;
        info->Release();
        track_.open = true;
        double start = 0;
        if (subtrack && SUCCEEDED(player_->GetPosition(&start)))
            track_.start = start;
        position_ = track_.start;
    }

    void Finish()
    {
        if (!track_.open)
            return;
        track_.open = false;
        if (directory_.empty())
            return;
        auto finite = [](double value) { return std::isfinite(value) ? value : 0.0; };
        std::ostringstream line;
        line.imbue(std::locale::classic());
        line << "{\"at\":" << (long long)time(nullptr) << ",\"path\":" << JsonString(track_.path)
             << ",\"title\":" << JsonString(track_.title) << ",\"artist\":" << JsonString(track_.artist)
             << ",\"album\":" << JsonString(track_.album) << ",\"genre\":" << JsonString(track_.genre)
             << ",\"bpm\":" << track_.bpm << ",\"duration\":" << finite(track_.duration)
             << ",\"listened\":" << std::max(0.0, finite(position_ - track_.start)) << "}\n";
        std::string text = line.str();
        // Append access: phone sync can be adding its plays at the same moment, and neither may overwrite the other
        HANDLE file = CreateFileW((directory_ + L"\\plays.jsonl").c_str(), FILE_APPEND_DATA,
                                  FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_ALWAYS,
                                  FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE)
            return;
        DWORD written = 0;
        WriteFile(file, text.data(), (DWORD)text.size(), &written, nullptr);
        CloseHandle(file);
    }

    Hook hook_;
    HomeWindow window_;
    IAIMPServiceMessageDispatcher* dispatcher_ = nullptr;
    IAIMPServicePlayer* player_ = nullptr;
    std::wstring directory_;
    Track track_;
    double position_ = 0;
    DjPrepTracker djPrep_;
    UINT_PTR autoOpenTimerId_ = 0;
};

Plugin g_plugin;

void CALLBACK AutoOpenTimer(HWND, UINT, UINT_PTR id, DWORD)
{
    KillTimer(nullptr, id);
    g_plugin.AutoOpen();
}

void WINAPI Hook::CoreMessage(LongWord message, int param1, void*, HRESULT*)
{
    owner_->OnMessage(message, param1);
}

}  // namespace

extern "C" __declspec(dllexport) HRESULT WINAPI AIMPPluginGetHeader(IAIMPPlugin** header)
{
    if (!header)
        return E_POINTER;
    *header = &g_plugin;
    return S_OK;
}
