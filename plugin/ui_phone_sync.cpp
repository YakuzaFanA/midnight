#include "ui_painter.h"

using namespace Gdiplus;

void Painter::PhoneSyncPage()
{
    const PhoneSyncState& sync = v.phone_sync;
    Heading(L"Sync with your phone", 28);
    auto line = [&](const wchar_t* text, Rgb color) {
        TextWrap(text, 14.0f, false, color, RectF((REAL)x0, (REAL)y, (REAL)std::min(cw, 620), 40.0f));
        y += Measure(text, 14.0f, false) > (float)std::min(cw, 620) ? 46 : 26;
    };
    auto button = [&](const wchar_t* label) {
        y += 10;
        v.phone_sync_action_rect_ = ActionPill(label, (float)x0, (float)y, 120.0f, 32.0f, View::Nav::OpenPhoneSync, {});
        y += 44;
    };
    if (sync.step == PhoneSyncState::Ready) {
        line(L"On your phone, open Midnight, then Settings, then Phone sync.", t.text);
        line(L"First time: type this code there. After that, just tap Sync on the phone.", t.text);
        line(L"Your phone and this PC must be on the same home network.", t.subtext);
        y += 10;
        std::wstring code = sync.code.substr(0, 5) + L" " + sync.code.substr(5);
        RectF card((REAL)x0, (REAL)y, Measure(code, 40.0f, true) + 64.0f, 88.0f);
        Fill(card, t.surface2, 8.0f);
        Text(code, 40.0f, true, t.text, card, StringAlignmentCenter, StringAlignmentCenter);
        y += 100;
    } else if (sync.step == PhoneSyncState::Done) {
        line(L"Sync complete.", t.text);
        button(L"Sync again");
    } else if (sync.step == PhoneSyncState::Stopped) {
        line(L"Syncing was turned off: no phone connected, or the code was wrong too often.", t.text);
        button(L"Try again");
    } else if (sync.step == PhoneSyncState::Failed) {
        line(L"Phone sync could not start. Midnight may already be syncing in another window.", t.text);
        button(L"Try again");
    } else {
        line(L"Getting ready", t.subtext);
    }
}
