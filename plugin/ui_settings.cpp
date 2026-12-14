#include "ui_painter.h"
#include "ui_icons.h"

using namespace ui_detail;
using namespace Gdiplus;

bool View::SetSettings(const SettingsState& state)
{
    bool changed = settings_.crossfade != state.crossfade || settings_.equalizer != state.equalizer ||
                   settings_.exclusive != state.exclusive || settings_.exclusiveAvailable != state.exclusiveAvailable ||
                   settings_.exclusiveActive != state.exclusiveActive ||
                   settings_.animations != state.animations || settings_.musicDirs != state.musicDirs ||
                   settings_.ownPlayer != state.ownPlayer || settings_.crossfadeSeconds != state.crossfadeSeconds ||
                   settings_.bands != state.bands || settings_.levelling != state.levelling ||
                   settings_.visualizerSync != state.visualizerSync ||
                   settings_.startWithWindows != state.startWithWindows || settings_.visualizer != state.visualizer;
    settings_ = state;
    return changed;
}

bool View::SetDraggedSetting(int x, int y)
{
    if (drag_setting_ == 10) {
        double seconds = 1.0 + std::round(SliderFraction(x, setting_fade_rect_) * 11.0);
        bool changed = seconds != settings_.crossfadeSeconds;
        settings_.crossfadeSeconds = seconds;
        return changed;
    }
    if (drag_setting_ == 11) {   // 10 ms steps from -60 (earlier) to +120 (later)
        int ms = -60 + 10 * (int)std::lround(SliderFraction(x, setting_sync_rect_) * 18.0);
        bool changed = ms != settings_.visualizerSync;
        settings_.visualizerSync = ms;
        return changed;
    }
    const RECT& r = setting_band_rects_[drag_setting_];
    if (r.bottom <= r.top)
        return false;
    double up = std::max(0.0, std::min(1.0, (double)(r.bottom - y) / (r.bottom - r.top)));
    float gain = (float)std::round(up * 24.0 - 12.0);
    bool changed = gain != settings_.bands[drag_setting_];
    settings_.bands[drag_setting_] = gain;
    return changed;
}

bool View::TypeScrobbleChar(wchar_t ch)
{
    if (!scrobble_focus_)
        return false;
    std::wstring& field = scrobble_token_;
    if (ch == L'\b') {
        if (field.empty())
            return false;
        field.pop_back();
        return true;
    }
    if (ch <= 32 || ch == 127 || field.size() >= 64)
        return false;
    field.push_back(ch);
    return true;
}

bool View::ScrobblePaste(const std::wstring& text)
{
    bool changed = false;
    for (wchar_t ch : text)
        changed = (ch > 32 && TypeScrobbleChar(ch)) || changed;
    return changed;
}

bool View::ClearScrobbleField()
{
    if (!scrobble_focus_ || scrobble_token_.empty())
        return false;
    scrobble_token_.clear();
    return true;
}

void View::ScrobbleLoggedIn(const std::wstring& user)
{
    scrobble_token_.clear();
    scrobble_focus_ = 0;
    scrobble = {ScrobbleState::Idle, true, true, user, {}};
}

RECT Painter::SettingToggleRow(const wchar_t* title, const wchar_t* subtitle, bool on, bool enabled, View::Nav nav, Action action,
                      float panelW, bool warning)
{
    RECT row = Rc((float)x0, (float)y, panelW, 60.0f);
    RectF rf = F(row);
    bool hover = enabled && Hover(row);
    Fill(rf, hover ? Mix(t.surface2, t.text, 0.06) : t.surface2, 8.0f);
    Rgb titleCol = enabled ? t.text : Mix(t.surface2, t.subtext, 0.55);
    Text(title, 14.0f, true, titleCol, RectF(rf.X + 16.0f, rf.Y + 10.0f, panelW - 84.0f, 20.0f), StringAlignmentNear,
         StringAlignmentCenter);
    float subtitleX = 16.0f;
    if (warning) {  // the danger sign sits in front of the line, in the accent colour
        RECT sign = Rc(rf.X + 16.0f, rf.Y + 32.0f, 16.0f, 18.0f);
        PhosphorIcon(sign, 16.0f, t.accent, kWarningFill);
        subtitleX += 22.0f;
    }
    Text(subtitle, 13.0f, false, t.subtext, RectF(rf.X + subtitleX, rf.Y + 32.0f, panelW - 68.0f - subtitleX, 18.0f),
         StringAlignmentNear, StringAlignmentCenter);

    float sw = 40.0f, sh = 22.0f;
    float sx = rf.GetRight() - 16.0f - sw;
    float sy = rf.Y + (rf.Height - sh) * 0.5f;
    Rgb trackCol = !enabled ? Mix(t.surface, t.text, 0.08) : (on ? t.accent : Mix(t.surface, t.text, 0.18));
    Fill(RectF(sx, sy, sw, sh), trackCol, sh * 0.5f);
    float knobD = 16.0f;
    float kx = on ? (sx + sw - knobD - 3.0f) : (sx + 3.0f);
    SolidBrush knob(Col(enabled ? t.text : t.subtext));
    g.FillEllipse(&knob, kx, sy + 3.0f, knobD, knobD);

    RECT clipped{};
    IntersectRect(&clipped, &row, &v.main_);
    if (enabled)
        AddHit(row, true, nav, action, true);
    y += 68;
    return clipped;
}

void Painter::SettingsSectionLabel(const wchar_t* label)
{
    Text(label, 13.0f, true, t.subtext, RectF((REAL)x0, (REAL)y, (REAL)cw, 20.0f), StringAlignmentNear, StringAlignmentCenter);
    y += 26;
}

void Painter::Slider(const RectF& bar, float at, bool on)
{
    float cy = bar.Y + bar.Height * 0.5f, x = bar.X + bar.Width * at;
    Fill(RectF(bar.X, cy - 2.0f, bar.Width, 4.0f), Mix(t.surface2, t.text, 0.18), 2.0f);
    if (at > 0.0f)
        Fill(RectF(bar.X, cy - 2.0f, x - bar.X, 4.0f), on ? t.accent : t.subtext, 2.0f);
    SolidBrush knob(Col(on ? t.text : t.subtext));
    g.FillEllipse(&knob, x - 6.0f, cy - 6.0f, 12.0f, 12.0f);
}

void Painter::EqualizerCard(float panelW, bool enabled)
{
    static const wchar_t* const names[10] = {L"31", L"62", L"125", L"250", L"500", L"1k", L"2k", L"4k", L"8k", L"16k"};
    bool on = enabled && v.settings_.equalizer;
    RectF card((REAL)x0, (REAL)y, panelW, 248.0f);
    Fill(card, t.surface2, 8.0f);
    float px = card.X + 16.0f, py = card.Y + 14.0f;
    for (int i = 0; i < (int)std::size(kEqualizerPresets); ++i) {
        float w = 30.0f + 7.5f * (float)wcslen(kEqualizerPresets[i].name);
        if (px + w > card.GetRight() - 16.0f)
            break;
        RECT pill = Rc(px, py, w, 28.0f);
        bool chosen = on && v.settings_.bands == kEqualizerPresets[i].bands;
        Fill(F(pill), chosen ? t.text : Mix(t.surface2, t.text, enabled && Hover(pill) ? 0.16 : 0.08), 14.0f);
        Text(kEqualizerPresets[i].name, 13.0f, false, chosen ? t.bg : enabled ? t.text : t.subtext,
             F(pill), StringAlignmentCenter, StringAlignmentCenter);
        Action choose;
        choose.track = i;
        if (enabled)
            AddHit(pill, true, View::Nav::EqualizerPreset, choose, true);
        px += w + 8.0f;
    }
    float step = (panelW - 32.0f) / 10.0f, top = card.Y + 84.0f, height = 120.0f;
    for (int i = 0; i < 10; ++i) {
        float cx = card.X + 16.0f + step * (i + 0.5f);
        float gain = v.settings_.bands[i], mid = top + height * 0.5f;
        float ky = mid - gain / 12.0f * height * 0.5f;
        RECT area = Rc(cx - step * 0.5f, top, step, height);
        v.setting_band_rects_[i] = area;
        Fill(RectF(cx - 2.0f, top, 4.0f, height), Mix(t.surface2, t.text, 0.18), 2.0f);
        if (gain != 0.0f)
            Fill(RectF(cx - 2.0f, std::min(ky, mid), 4.0f, std::fabs(ky - mid)), on ? t.accent : t.subtext, 2.0f);
        SolidBrush knob(Col(on ? t.text : t.subtext));
        g.FillEllipse(&knob, cx - 6.0f, ky - 6.0f, 12.0f, 12.0f);
        std::wstring value = (gain > 0.0f ? L"+" : L"") + std::to_wstring((int)gain);
        Text(value, 11.0f, false, t.subtext, RectF(cx - step * 0.5f, top - 26.0f, step, 16.0f), StringAlignmentCenter,
             StringAlignmentCenter);
        Text(names[i], 11.0f, false, t.subtext, RectF(cx - step * 0.5f, top + height + 12.0f, step, 16.0f), StringAlignmentCenter,
             StringAlignmentCenter);
        Action drag;
        drag.track = i;
        if (enabled)
            AddHit(area, true, View::Nav::DragSetting, drag, true);
    }
    y += 256;
}

// The token box: with the typing it has a ring and a caret, and the token shows as dots
RECT Painter::ScrobbleBox(const wchar_t* hint, const std::wstring& text, bool secret, bool focused, float panelW, View::Nav nav)
{
    RECT rc = Rc((float)x0 + 16.0f, (float)y, panelW - 32.0f, 40.0f);
    RectF box = F(rc);
    Fill(box, Mix(t.surface, t.text, 0.08), 8.0f);
    if (focused) {
        Pen ring(Col(kHarbor), 1.6f);
        GraphicsPath ringPath;
        RoundPath(ringPath, box, 8.0f);
        g.DrawPath(&ring, &ringPath);
    }
    const std::wstring shown = secret ? std::wstring(text.size(), L'\x2022') : text;
    Text(text.empty() ? std::wstring(hint) : shown, 14.0f, false, text.empty() ? t.subtext : t.text,
         RectF(box.X + 12.0f, box.Y, box.Width - 24.0f, box.Height), StringAlignmentNear, StringAlignmentCenter);
    if (focused) {
        float caretX = box.X + 12.0f + std::min(box.Width - 26.0f, CaretOffset(shown, 14.0f, false));
        SolidBrush caretBrush(Col(t.text));
        g.FillRectangle(&caretBrush, caretX, box.Y + 10.0f, 2.0f, box.Height - 20.0f);
    }
    AddHit(rc, true, nav, {}, false);
    y += 48;
    RECT clipped{};
    return IntersectRect(&clipped, &rc, &v.main_) ? clipped : RECT{};
}

void Painter::ScrobbleSection(float panelW)
{
    const ScrobbleState& s = v.scrobble;
    SettingsSectionLabel(L"Scrobbling");
    if (s.connected) {
        std::wstring who = s.user.empty() ? L"Sending what you play to ListenBrainz" : L"Sending what you play to ListenBrainz as " + s.user;
        v.scrobble_toggle_rect_ = SettingToggleRow(L"Scrobbling", who.c_str(), s.on, true, View::Nav::ScrobbleSetOn, {}, panelW);
        if (!s.error.empty())
            Text(s.error, 13.0f, false, t.accent, RectF((REAL)x0, (REAL)y - 4.0f, panelW, 20.0f), StringAlignmentNear,
                 StringAlignmentCenter);
        ActionPill(L"Disconnect", (float)x0, (float)y + (s.error.empty() ? 0.0f : 20.0f), 120.0f, 32.0f,
                   View::Nav::ScrobbleDisconnect, {});
        y += 50 + (s.error.empty() ? 0 : 20);
        return;
    }
    const float cardH = 176.0f;
    RectF card((REAL)x0, (REAL)y, panelW, cardH);
    Fill(card, t.surface2, 8.0f);
    Text(L"Connect ListenBrainz", 14.0f, true, t.text, RectF(card.X + 16.0f, card.Y + 10.0f, panelW - 190.0f, 20.0f),
         StringAlignmentNear, StringAlignmentCenter);
    ActionPill(L"Get my token", card.GetRight() - 16.0f - 130.0f, card.Y + 8.0f, 130.0f, 28.0f,
               View::Nav::OpenScrobbleTokenPage, {});
    Text(L"Log in to the free ListenBrainz site, copy your user token from its settings page and paste it here.", 13.0f, false,
         t.subtext, RectF(card.X + 16.0f, card.Y + 38.0f, panelW - 32.0f, 20.0f), StringAlignmentNear, StringAlignmentCenter);
    y += 68;
    v.scrobble_token_rect_ = ScrobbleBox(L"User token", v.scrobble_token_, true, v.scrobble_focus_ == 1, panelW,
                                         View::Nav::FocusScrobbleToken);
    const bool busy = s.step == ScrobbleState::Working;
    const float bx = card.X + 16.0f, by = (float)y + 4.0f;
    RECT loginRc = Rc(bx, by, 150.0f, 32.0f);
    if (busy || v.scrobble_token_.empty()) {
        Fill(F(loginRc), Mix(t.surface2, t.text, 0.04), 16.0f);
        Text(busy ? L"Checking\x2026" : L"Connect", 13.0f, true, Mix(t.surface2, t.subtext, 0.6), F(loginRc),
             StringAlignmentCenter, StringAlignmentCenter);
        IntersectRect(&v.scrobble_login_rect_, &loginRc, &v.main_);
    } else {
        v.scrobble_login_rect_ = ActionPill(L"Connect", bx, by, 150.0f, 32.0f, View::Nav::ScrobbleConnect,
                                            {Action::ScrobbleConnect, -1, -1, -1, v.scrobble_token_}, true);
    }
    if (!s.error.empty())
        Text(s.error, 13.0f, false, t.accent, RectF(bx + 162.0f, by, panelW - 32.0f - 162.0f, 32.0f), StringAlignmentNear,
             StringAlignmentCenter);
    y = (int)(card.Y + cardH) + 10;
}

void Painter::SettingsPage()
{
    Heading(L"Settings", 28);
    float panelW = std::min<float>(680.0f, (float)cw);

    SettingsSectionLabel(L"Playback");
    const bool effects = !v.settings_.exclusiveActive;
    if (v.settings_.ownPlayer) {
        const bool exclusiveFallback = v.settings_.exclusive && !v.settings_.exclusiveActive && v.now_.state == 2;
        const wchar_t* exclusiveHint = !v.settings_.exclusiveAvailable ? L"Unavailable (BASS WASAPI could not load)" :
            exclusiveFallback ? L"Using shared output for this song; the device won't take its format" :
            L"You will not be able to hear anything else with this on";
        v.setting_exclusive_rect_ = SettingToggleRow(
            L"Exclusive mode", exclusiveHint, v.settings_.exclusive, v.settings_.exclusiveAvailable,
            View::Nav::ToggleExclusive, {Action::ChangeSound}, panelW,
            v.settings_.exclusiveAvailable && !exclusiveFallback);
    }
    v.setting_crossfade_rect_ = SettingToggleRow(
        L"Crossfade", effects ? L"Blend tracks smoothly when switching songs" : L"Paused in exclusive mode",
        v.settings_.crossfade, effects,
        View::Nav::ToggleCrossfade, {Action::ToggleCrossfade}, panelW);
    if (v.settings_.ownPlayer) {
        RectF card((REAL)x0, (REAL)y, panelW, 48.0f);
        Fill(card, t.surface2, 8.0f);
        Text(L"Crossfade length", 14.0f, true, t.text, RectF(card.X + 16.0f, card.Y, 150.0f, 48.0f), StringAlignmentNear,
             StringAlignmentCenter);
        Text(std::to_wstring((int)v.settings_.crossfadeSeconds) + L" s", 13.0f, false, t.subtext,
             RectF(card.GetRight() - 56.0f, card.Y, 40.0f, 48.0f), StringAlignmentFar, StringAlignmentCenter);
        RECT bar = Rc(card.X + 180.0f, card.Y + 14.0f, panelW - 250.0f, 20.0f);
        v.setting_fade_rect_ = bar;
        Slider(F(bar), (float)((v.settings_.crossfadeSeconds - 1.0) / 11.0), effects && v.settings_.crossfade);
        Action drag;
        drag.track = 10;
        if (effects)
            AddHit(bar, true, View::Nav::DragSetting, drag, true);
        y += 56;
        SettingToggleRow(L"Normalize volume",
                         effects ? L"Makes sure all songs play at the same volume" : L"Paused in exclusive mode",
                         v.settings_.levelling, effects,
                         View::Nav::ToggleLevelling, {Action::ChangeSound}, panelW);
    }
    v.setting_equalizer_rect_ = SettingToggleRow(
        L"Equalizer", !effects ? L"Paused in exclusive mode" :
        v.settings_.ownPlayer ? L"Shape the sound with the sliders below" : L"Use player equalizer settings",
        v.settings_.equalizer, effects, View::Nav::ToggleEqualizer, {Action::ToggleEqualizer}, panelW);
    if (v.settings_.ownPlayer)
        EqualizerCard(panelW, effects);
    y += 10;

    SettingsSectionLabel(L"Midnight");
    v.setting_dj_rect_ = {};
    if (v.settings_.dj)
        v.setting_dj_rect_ = SettingToggleRow(
            L"Midnight DJ", v.dj_.ready ? L"Voice intros and curated sets" : L"Loading DJ assets...", v.dj_.enabled,
            v.dj_.ready, View::Nav::ToggleDj, {Action::ToggleDj}, panelW);
    v.setting_animations_rect_ = SettingToggleRow(
        L"Animations", L"Fade and slide transitions between screens", v.settings_.animations, true,
        View::Nav::ToggleAnimations, {Action::ToggleAnimations}, panelW);
    v.setting_discord_rect_ = SettingToggleRow(
        L"Discord status", L"Share current song activity in Discord", v.settings_.discord, true,
        View::Nav::ToggleDiscord, {Action::ToggleDiscord}, panelW);
    if (v.settings_.ownPlayer)
        v.setting_visualizer_rect_ = SettingToggleRow(
            L"Visualizer", L"Bars and pictures that move with the music", v.settings_.visualizer, true,
            View::Nav::ToggleVisualizer, {Action::ToggleVisualizer}, panelW);
    if (v.settings_.ownPlayer && v.settings_.visualizer) {
        RectF card((REAL)x0, (REAL)y, panelW, 48.0f);
        Fill(card, t.surface2, 8.0f);
        Text(L"Visualizer sync", 14.0f, true, t.text, RectF(card.X + 16.0f, card.Y, 150.0f, 48.0f), StringAlignmentNear,
             StringAlignmentCenter);
        const int ms = v.settings_.visualizerSync;
        Text((ms > 0 ? L"+" : L"") + std::to_wstring(ms) + L" ms", 13.0f, false, t.subtext,
             RectF(card.GetRight() - 70.0f, card.Y, 54.0f, 48.0f), StringAlignmentFar, StringAlignmentCenter);
        RECT bar = Rc(card.X + 180.0f, card.Y + 14.0f, panelW - 264.0f, 20.0f);
        v.setting_sync_rect_ = bar;
        Slider(F(bar), (float)((ms + 60) / 180.0), true);
        Action drag;
        drag.track = 11;
        AddHit(bar, true, View::Nav::DragSetting, drag, true);
        y += 56;
    }
    v.setting_online_rect_ = SettingToggleRow(
        L"Online lookups", L"Find missing covers, lyrics and song facts on the web", v.settings_.online, true,
        View::Nav::ToggleOnline, {Action::ToggleOnline}, panelW);
    y += 10;

    float btnW = 108.0f;
    Text(L"Library folders", 13.0f, true, t.subtext, RectF((REAL)x0, (REAL)y, panelW - btnW - 12.0f, 20.0f),
         StringAlignmentNear, StringAlignmentCenter);
    Text(L"Folders scanned for Your songs and mixes", 13.0f, false, t.subtext,
         RectF((REAL)x0, (REAL)y + 19.0f, panelW - btnW - 12.0f, 18.0f), StringAlignmentNear, StringAlignmentCenter);
    v.setting_add_folder_rect_ = ActionPill(L"Add folder", (float)x0 + panelW - btnW, (float)y + 2.0f, btnW, 32.0f,
                                            View::Nav::AddMusicFolder, {Action::AddMusicFolder});
    y += 44;

    int dirCount = (int)v.settings_.musicDirs.size();
    float cardH = dirCount > 0 ? (float)dirCount * 46.0f : 48.0f;
    RectF card((REAL)x0, (REAL)y, panelW, cardH);
    Fill(card, t.surface2, 8.0f);
    if (dirCount == 0) {
        Text(L"No folders added yet.", 13.0f, false, t.subtext, RectF(card.X + 16.0f, card.Y, panelW - 32.0f, cardH),
             StringAlignmentNear, StringAlignmentCenter);
    } else {
        for (int i = 0; i < dirCount; ++i) {
            float ry = card.Y + i * 46.0f;
            if (i > 0) {
                Pen sep(Col(Mix(t.surface2, t.text, 0.08)), 1.0f);
                g.DrawLine(&sep, card.X + 14.0f, ry, card.GetRight() - 14.0f, ry);
            }
            Text(v.settings_.musicDirs[i], 13.0f, false, t.text,
                 RectF(card.X + 16.0f, ry, std::max(40.0f, panelW - 116.0f), 46.0f), StringAlignmentNear, StringAlignmentCenter);
            v.setting_remove_folder_rects_.push_back(ActionPill(L"Remove", card.GetRight() - 88.0f, ry + 9.0f, 74.0f, 28.0f,
                                                                View::Nav::RemoveMusicFolder,
                                                                {Action::RemoveMusicFolder, -1, i, -1}));
        }
    }
    y += (int)cardH + 18;

    if (v.settings_.ownPlayer) {
        SettingsSectionLabel(L"Sound output");
        RectF card((REAL)x0, (REAL)y, panelW, 60.0f);
        Fill(card, t.surface2, 8.0f);
        Text(L"Playing on", 14.0f, true, t.text, RectF(card.X + 16.0f, card.Y + 10.0f, panelW - 140.0f, 20.0f),
             StringAlignmentNear, StringAlignmentCenter);
        Text(FriendlyOutputName(v.current_output_), 13.0f, false, t.subtext,
             RectF(card.X + 16.0f, card.Y + 32.0f, panelW - 140.0f, 18.0f), StringAlignmentNear, StringAlignmentCenter);
        ActionPill(L"Change", card.GetRight() - 100.0f, card.Y + 14.0f, 84.0f, 32.0f, View::Nav::ToggleConnectPanel, {});
        y += 78;
        SettingsSectionLabel(L"System");
        SettingToggleRow(L"Start with Windows", L"Open Midnight when you sign in", v.settings_.startWithWindows, true,
                         View::Nav::ToggleStartWithWindows, {Action::ChangeSound}, panelW);
    }
    y += 10;
    ScrobbleSection(panelW);
}
