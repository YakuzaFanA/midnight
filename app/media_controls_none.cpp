// Windows 7 has no media card for apps: the media keys and the song card are left out of that build.
#include "media_controls.h"

namespace media_controls {
void Open(HWND, UINT) {}
void Update(const TrackItem&, int) {}
void Close() {}
}
