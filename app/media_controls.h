#pragma once
#include <windows.h>

#include "ui_view.h"

// The media keys and the song card Windows shows with the volume and on the lock screen.
namespace media_controls {
enum Button { kPlay = 1, kPause, kNext, kPrevious };
void Open(HWND window, UINT message);  // a pressed button arrives as PostMessage(window, message, Button, 0)
void Update(const TrackItem& track, int playerState);
void Close();

// What the card shows: a new song, or tags and cover read later for the same one, change it
inline std::wstring CardKey(const TrackItem& track)
{
    return track.path + L'\n' + track.title + L'\n' + track.artist + L'\n' + track.album + L'\n' + track.art;
}
}
