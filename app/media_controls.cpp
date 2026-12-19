#include "media_controls.h"

#include <atomic>

#include <systemmediatransportcontrolsinterop.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Media.h>
#include <winrt/Windows.Storage.h>
#include <winrt/Windows.Storage.Streams.h>

using namespace winrt::Windows::Media;
using winrt::Windows::Foundation::AsyncStatus;
using winrt::Windows::Storage::StorageFile;
using winrt::Windows::Storage::Streams::RandomAccessStreamReference;

namespace media_controls {
namespace {
SystemMediaTransportControls controls{nullptr};
std::wstring shown;
std::atomic<unsigned> card{0};  // a cover that arrives after the next song was shown is not used
}

void Open(HWND window, UINT message)
{
    try {
        auto interop = winrt::get_activation_factory<SystemMediaTransportControls, ISystemMediaTransportControlsInterop>();
        winrt::check_hresult(interop->GetForWindow(window, winrt::guid_of<SystemMediaTransportControls>(), winrt::put_abi(controls)));
        controls.IsPlayEnabled(true);
        controls.IsPauseEnabled(true);
        controls.IsNextEnabled(true);
        controls.IsPreviousEnabled(true);
        controls.ButtonPressed([window, message](auto&&, const SystemMediaTransportControlsButtonPressedEventArgs& args) {
            auto pressed = args.Button();
            int button = pressed == SystemMediaTransportControlsButton::Play       ? kPlay
                         : pressed == SystemMediaTransportControlsButton::Pause    ? kPause
                         : pressed == SystemMediaTransportControlsButton::Next     ? kNext
                         : pressed == SystemMediaTransportControlsButton::Previous ? kPrevious
                                                                                   : 0;
            if (button)
                PostMessageW(window, message, button, 0);
        });
    } catch (const winrt::hresult_error&) {
        controls = nullptr;  // Windows without media controls: the player works without them
    }
}

void Update(const TrackItem& track, int playerState)
{
    if (!controls)
        return;
    try {
        controls.PlaybackStatus(playerState == 2   ? MediaPlaybackStatus::Playing
                                : playerState == 1 ? MediaPlaybackStatus::Paused
                                                   : MediaPlaybackStatus::Stopped);
        if (CardKey(track) == shown)
            return;
        shown = CardKey(track);
        const unsigned mine = ++card;
        auto display = controls.DisplayUpdater();
        display.ClearAll();
        display.Type(MediaPlaybackType::Music);
        display.MusicProperties().Title(track.title);
        display.MusicProperties().Artist(track.artist);
        display.MusicProperties().AlbumTitle(track.album);
        display.Update();
        if (track.art.empty())
            return;
        StorageFile::GetFileFromPathAsync(track.art).Completed([display, mine](auto&& found, AsyncStatus status) {
            if (status != AsyncStatus::Completed || mine != card)
                return;
            try {
                display.Thumbnail(RandomAccessStreamReference::CreateFromFile(found.GetResults()));
                display.Update();
            } catch (const winrt::hresult_error&) {
            }
        });
    } catch (const winrt::hresult_error&) {
    }
}

void Close() { controls = nullptr; }
}
