#include "../app/audio_band.h"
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
                   settings_.bands != state.bands || settings_.eqHz != state.eqHz || settings_.eqQ != state.eqQ ||
                   settings_.eqType != state.eqType || settings_.eqCount != state.eqCount || settings_.dither != state.dither || settings_.preamp != state.preamp || settings_.autoPreamp != state.autoPreamp || settings_.levelling != state.levelling ||
                   settings_.visualizerSync != state.visualizerSync ||
                   settings_.startWithWindows != state.startWithWindows || settings_.visualizer != state.visualizer;
    settings_ = state;
    return changed;
}

bool View::SetDraggedSetting(int x, int y)
{
    if (drag_setting_ == kDragColor || drag_setting_ == kDragColor + 1) {
        const double before[3] = {color_hsv_[0], color_hsv_[1], color_hsv_[2]};
        if (drag_setting_ == kDragColor) {
            const RECT& r = setting_color_rects_[0];
            const double dx = x - (r.left + r.right) / 2.0, dy = y - (r.top + r.bottom) / 2.0;
            color_hsv_[0] = std::fmod(std::atan2(dy, dx) * 180 / 3.14159265358979 + 360, 360.0);
            color_hsv_[1] = std::min(1.0, std::hypot(dx, dy) / std::max(1L, (r.right - r.left) / 2));
        } else {
            color_hsv_[2] = SliderFraction(x, setting_color_rects_[1]);
        }
        PickThemeColor(theme, color_target_, color_hsv_);
        return before[0] != color_hsv_[0] || before[1] != color_hsv_[1] || before[2] != color_hsv_[2];
    }
    if (drag_setting_ == kDragFade) {
        double seconds = 1.0 + std::round(SliderFraction(x, setting_fade_rect_) * 11.0);
        bool changed = seconds != settings_.crossfadeSeconds;
        settings_.crossfadeSeconds = seconds;
        return changed;
    }
    if (drag_setting_ == kDragSync) {   // 10 ms steps from -60 (earlier) to +120 (later)
        int ms = -60 + 10 * (int)std::lround(SliderFraction(x, setting_sync_rect_) * 18.0);
        bool changed = ms != settings_.visualizerSync;
        settings_.visualizerSync = ms;
        return changed;
    }
    if (drag_setting_ == kDragPreamp) {   // whole dB from -12 to +12
        float db = (float)std::lround(SliderFraction(x, setting_preamp_rect_) * 24.0 - 12.0);
        bool changed = db != settings_.preamp;
        settings_.preamp = db;
        return changed;
    }
    if (drag_setting_ == kDragWidth) {   // Q from 0.2 to 10, evenly on a log scale
        const int i = std::max(0, std::min(settings_.eqCount - 1, eq_selected_));
        const float q = (float)(std::round(0.2 * std::pow(50.0, SliderFraction(x, setting_width_rect_)) * 10) / 10);
        bool changed = q != settings_.eqQ[i];
        settings_.eqQ[i] = q;
        return changed;
    }
    const RECT& r = setting_band_rects_[drag_setting_];
    const RECT& graph = setting_eq_graph_rect_;
    if (r.bottom <= r.top || graph.right <= graph.left)
        return false;
    bool changed = false;
    // Sideways movement moves the point's frequency, but not the small wobble of a straight up or down drag
    if (std::abs(x - eq_press_x_) > 6)
        eq_press_x_ = -100000;
    if (eq_press_x_ == -100000) {
        const double across = std::max(0.0, std::min(1.0, (double)(x - graph.left) / (graph.right - graph.left)));
        const float hz = (float)std::round(20.0 * std::pow(1000.0, across));
        changed |= hz != settings_.eqHz[drag_setting_];
        settings_.eqHz[drag_setting_] = hz;
    }
    const float gain = EqGainFor(drag_setting_, EqDb(y));  // after the move, so the dot stays under the pointer
    changed |= gain != settings_.bands[drag_setting_];
    settings_.bands[drag_setting_] = gain;
    return changed;
}

double View::EqDb(int y) const
{
    const RECT& graph = setting_eq_graph_rect_;
    const double up = (double)(graph.bottom - y) / std::max(1L, graph.bottom - graph.top);
    return std::max(0.0, std::min(1.0, up)) * 24.0 - 12.0;
}

// The dot sits on the curve, which is every filter added up: take away what the others give there. A shelf gives
// half its gain at its own frequency.
float View::EqGainFor(int point, double db) const
{
    const float hz = settings_.eqHz[point];
    double others = 0;
    for (int i = 0; i < settings_.eqCount; ++i) {
        if (i == point)
            continue;
        midnight_audio::Band band;
        band.Set(settings_.eqHz[i], settings_.bands[i], 44100, settings_.eqQ[i], settings_.eqType[i]);
        if (band.on)
            others += band.Db(hz, 44100);
    }
    const double share = settings_.eqType[point] == midnight_audio::kPeak ? 1.0 : 0.5;
    return (float)std::max(-12.0, std::min(12.0, std::round((db - others) / share)));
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
    Fill(RectF(sx, sy, sw, sh), trackCol, 4.0f);
    float knobD = 16.0f;
    float kx = on ? (sx + sw - knobD - 3.0f) : (sx + 3.0f);
    Fill(RectF(kx, sy + 3.0f, knobD, knobD), enabled ? t.text : t.subtext, 2.0f);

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
    bool on = enabled && v.settings_.equalizer;
    const SettingsState& s = v.settings_;
    const SettingsState plain;  // the ten octave bands the presets are made for
    const bool plainShape = s.eqCount == plain.eqCount && s.eqHz == plain.eqHz && s.eqQ == plain.eqQ && s.eqType == plain.eqType;
    RectF card((REAL)x0, (REAL)y, panelW, 380.0f);
    Fill(card, t.surface2, 8.0f);
    auto pillAt = [&](const RECT& pill, const wchar_t* label, bool chosen) {
        Fill(F(pill), chosen ? t.text : Mix(t.surface2, t.text, enabled && Hover(pill) ? 0.16 : 0.08), 6.0f);
        Text(label, 13.0f, false, chosen ? t.bg : enabled ? t.text : t.subtext, F(pill), StringAlignmentCenter,
             StringAlignmentCenter);
    };
    float px = card.X + 16.0f, py = card.Y + 14.0f;
    for (int i = 0; i < (int)std::size(kEqualizerPresets); ++i) {
        float w = 30.0f + 7.5f * (float)wcslen(kEqualizerPresets[i].name);
        if (px + w > card.GetRight() - 16.0f)
            break;
        RECT pill = Rc(px, py, w, 28.0f);
        pillAt(pill, kEqualizerPresets[i].name, on && plainShape && s.bands == kEqualizerPresets[i].bands);
        Action choose;
        choose.track = i;
        if (enabled)
            AddHit(pill, true, View::Nav::EqualizerPreset, choose, true);
        px += w + 8.0f;
    }

    // The curve: 20 Hz to 20 kHz on a log axis, -12 to +12 dB
    const RectF graph(card.X + 44.0f, card.Y + 56.0f, panelW - 60.0f, 180.0f);
    v.setting_eq_graph_rect_ = Rc(graph.X, graph.Y, graph.Width, graph.Height);
    auto atX = [&](double hz) { return graph.X + graph.Width * (float)(std::log(hz / 20.0) / std::log(1000.0)); };
    auto atY = [&](double db) {
        return graph.Y + graph.Height * (float)(0.5 - std::max(-12.0, std::min(12.0, db)) / 24.0);
    };
    Pen grid(Col(Mix(t.surface2, t.text, 0.10)), 1.0f);
    for (int db : {-12, -6, 0, 6, 12}) {
        g.DrawLine(&grid, graph.X, atY(db), graph.GetRight(), atY(db));
        Text((db > 0 ? L"+" : L"") + std::to_wstring(db), 10.0f, false, t.subtext,
             RectF(card.X + 6.0f, atY(db) - 8.0f, 32.0f, 16.0f), StringAlignmentFar, StringAlignmentCenter);
    }
    const std::pair<double, const wchar_t*> marks[] = {{20, L"20"}, {100, L"100"}, {1000, L"1k"}, {10000, L"10k"}, {20000, L"20k"}};
    for (const auto& mark : marks) {
        g.DrawLine(&grid, atX(mark.first), graph.Y, atX(mark.first), graph.GetBottom());
        Text(mark.second, 10.0f, false, t.subtext, RectF(atX(mark.first) - 20.0f, graph.GetBottom() + 4.0f, 40.0f, 14.0f),
             StringAlignmentCenter, StringAlignmentCenter);
    }
    const int count = std::max(10, std::min(20, s.eqCount));
    midnight_audio::Band curve[20];  // drawn from the same filters the sound goes through
    for (int i = 0; i < count; ++i)
        curve[i].Set(s.eqHz[i], s.bands[i], 44100, s.eqQ[i], s.eqType[i]);
    std::vector<float> across;  // every couple of pixels, and exactly under each dot so none sits off the line
    for (float x = 0; x <= graph.Width; x += 2.0f)
        across.push_back(x);
    for (int i = 0; i < count; ++i)
        across.push_back(atX(s.eqHz[i]) - graph.X);
    std::sort(across.begin(), across.end());
    std::vector<PointF> line;
    for (float x : across) {
        const double hz = 20.0 * std::pow(1000.0, x / graph.Width);
        line.push_back(PointF(graph.X + x, atY(midnight_audio::CurveDb(curve, hz, 44100))));
    }
    Pen stroke(Col(on ? t.accent : t.subtext), 2.0f);
    g.DrawLines(&stroke, line.data(), (INT)line.size());

    // A click on the graph away from the dots adds one there
    if (enabled && count < 20)
        AddHit(v.setting_eq_graph_rect_, true, View::Nav::AddEqPoint, {}, true);
    const int chosen = std::max(0, std::min(count - 1, v.eq_selected_));
    for (int i = 0; i < count; ++i) {
        const float cx = atX(s.eqHz[i]), ky = atY(midnight_audio::CurveDb(curve, s.eqHz[i], 44100));
        RECT area = Rc(cx - 9.0f, ky - 9.0f, 18.0f, 18.0f);
        v.setting_band_rects_[i] = area;
        SolidBrush knob(Col(on ? t.text : t.subtext));
        g.FillEllipse(&knob, cx - 5.0f, ky - 5.0f, 10.0f, 10.0f);
        if (i == chosen) {
            Pen ring(Col(on ? t.accent : t.subtext), 2.0f);
            g.DrawEllipse(&ring, cx - 8.0f, ky - 8.0f, 16.0f, 16.0f);
        }
        Action drag;
        drag.track = i;
        if (enabled)
            AddHit(area, true, View::Nav::DragSetting, drag, true);
    }

    // The chosen point: where it sits, how wide it is and its shape
    const float hz = s.eqHz[chosen], gain = s.bands[chosen];
    wchar_t text[64];
    if (hz < 1000)
        swprintf_s(text, L"%.0f Hz   %+.0f dB", hz, gain);
    else
        swprintf_s(text, L"%.1f kHz   %+.0f dB", hz / 1000, gain);
    Text(text, 13.0f, false, t.text, RectF(card.X + 16.0f, card.Y + 256.0f, 200.0f, 20.0f), StringAlignmentNear,
         StringAlignmentCenter);
    v.setting_remove_rect_ = {};
    if (chosen >= 10) {  // only the listener's own points can go
        v.setting_remove_rect_ = Rc(card.GetRight() - 130.0f, card.Y + 252.0f, 114.0f, 28.0f);
        pillAt(v.setting_remove_rect_, L"Remove point", false);
        if (enabled)
            AddHit(v.setting_remove_rect_, true, View::Nav::RemoveEqPoint, {Action::ChangeSound}, true);
    } else {
        Text(L"Click the graph to add a point", 12.0f, false, t.subtext,
             RectF(card.GetRight() - 236.0f, card.Y + 256.0f, 220.0f, 20.0f), StringAlignmentFar, StringAlignmentCenter);
    }

    auto slider = [&](float row, const wchar_t* label, const std::wstring& value, float at, int track, RECT& rect) {
        Text(label, 13.0f, true, on ? t.text : t.subtext, RectF(card.X + 16.0f, row, 64.0f, 32.0f), StringAlignmentNear,
             StringAlignmentCenter);
        rect = Rc(card.X + 84.0f, row + 6.0f, panelW - 290.0f, 20.0f);
        Slider(F(rect), at, on);
        Text(value, 13.0f, false, t.subtext, RectF(card.GetRight() - 198.0f, row, 56.0f, 32.0f), StringAlignmentFar,
             StringAlignmentCenter);
        Action drag;
        drag.track = track;
        if (enabled)
            AddHit(rect, true, View::Nav::DragSetting, drag, true);
    };
    wchar_t width[16];
    swprintf_s(width, L"Q %.1f", s.eqQ[chosen]);
    slider(card.Y + 286.0f, L"Width", width, (float)(std::log(s.eqQ[chosen] / 0.2) / std::log(50.0)), View::kDragWidth,
           v.setting_width_rect_);
    static const wchar_t* const shapes[3] = {L"Peak", L"Low shelf", L"High shelf"};
    RECT shape = Rc(card.GetRight() - 130.0f, card.Y + 288.0f, 114.0f, 28.0f);
    pillAt(shape, shapes[s.eqType[chosen]], false);
    if (enabled)
        AddHit(shape, true, View::Nav::CycleEqShape, {Action::ChangeSound}, true);

    const float db = s.preamp;
    slider(card.Y + 328.0f, L"Preamp", (db > 0 ? L"+" : L"") + std::to_wstring((int)db) + L" dB", (db + 12.0f) / 24.0f, View::kDragPreamp,
           v.setting_preamp_rect_);
    RECT automatic = Rc(card.GetRight() - 130.0f, card.Y + 330.0f, 114.0f, 28.0f);
    pillAt(automatic, L"Auto-Preamp", on && s.autoPreamp);
    if (enabled)
        AddHit(automatic, true, View::Nav::ToggleAutoPreamp, {Action::ChangeSound}, true);
    y += 388;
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
        Fill(F(loginRc), Mix(t.surface2, t.text, 0.04), 6.0f);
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

void Painter::ColorCard(float panelW)
{
    v.SyncColorSliders();
    RectF card((REAL)x0, (REAL)y, panelW, 230.0f);
    Fill(card, t.surface2, 8.0f);
    auto button = [&](const RECT& rc, const wchar_t* label, bool chosen) {
        Fill(F(rc), chosen ? t.text : Mix(t.surface2, t.text, Hover(rc) ? 0.16 : 0.08), 6.0f);
        Text(label, 13.0f, false, chosen ? t.bg : t.text, F(rc), StringAlignmentCenter, StringAlignmentCenter);
    };
    const wchar_t* const targets[2] = {L"Accent", L"Background"};
    for (int i = 0; i < 2; ++i) {
        RECT rc = Rc(card.X + 16.0f + i * 112.0f, card.Y + 14.0f, 104.0f, 28.0f);
        v.setting_color_target_rects_[i] = rc;
        button(rc, targets[i], v.color_target_ == i);
        Action pick;
        pick.track = i;
        AddHit(rc, true, View::Nav::ColorTarget, pick, true);
    }
    v.setting_color_reset_rect_ = Rc(card.GetRight() - 120.0f, card.Y + 14.0f, 104.0f, 28.0f);
    button(v.setting_color_reset_rect_, L"Reset", false);
    AddHit(v.setting_color_reset_rect_, true, View::Nav::ResetColors, {Action::ChangeTheme}, true);
    Fill(RectF(card.GetRight() - 156.0f, card.Y + 14.0f, 28.0f, 28.0f), v.color_target_ == 0 ? t.accent : t.bg, 4.0f);

    // The wheel: hue round it, saturation from the middle out. Made once, at twice its drawn size to stay sharp.
    static constexpr int kPixels = 320;
    static const std::vector<DWORD> wheel = [] {
        std::vector<DWORD> out(kPixels * kPixels, 0);
        const double half = kPixels / 2.0;
        for (int py = 0; py < kPixels; ++py)
            for (int px = 0; px < kPixels; ++px) {
                const double dx = px + 0.5 - half, dy = py + 0.5 - half, from = std::hypot(dx, dy);
                const double edge = std::min(1.0, half - from);
                if (edge <= 0)
                    continue;
                const double hsv[3] = {std::fmod(std::atan2(dy, dx) * 180 / 3.14159265358979 + 360, 360.0), from / half, 1};
                Theme picked;
                PickThemeColor(picked, 0, hsv);
                out[py * kPixels + px] = (DWORD)(edge * 255) << 24 | picked.accent.r << 16 | picked.accent.g << 8 | picked.accent.b;
            }
        return out;
    }();
    const RectF disc(card.X + 16.0f, card.Y + 54.0f, 160.0f, 160.0f);
    v.setting_color_rects_[0] = Rc(disc.X, disc.Y, disc.Width, disc.Height);
    Bitmap bitmap(kPixels, kPixels, kPixels * 4, PixelFormat32bppARGB, (BYTE*)wheel.data());
    g.DrawImage(&bitmap, disc);
    const double angle = v.color_hsv_[0] * 3.14159265358979 / 180, reach = v.color_hsv_[1] * disc.Width / 2;
    const float markX = disc.X + disc.Width / 2 + (float)(std::cos(angle) * reach);
    const float markY = disc.Y + disc.Height / 2 + (float)(std::sin(angle) * reach);
    Pen dark(Color(200, 0, 0, 0), 3.5f), light(Color(255, 255, 255, 255), 1.5f);
    g.DrawEllipse(&dark, markX - 7.0f, markY - 7.0f, 14.0f, 14.0f);
    g.DrawEllipse(&light, markX - 7.0f, markY - 7.0f, 14.0f, 14.0f);

    const float side = disc.GetRight() + 24.0f;
    Text(L"Brightness", 13.0f, true, t.text, RectF(side, card.Y + 104.0f, 120.0f, 20.0f), StringAlignmentNear,
         StringAlignmentCenter);
    RECT bar = Rc(side, card.Y + 132.0f, card.GetRight() - side - 20.0f, 20.0f);
    v.setting_color_rects_[1] = bar;
    Slider(F(bar), (float)v.color_hsv_[2], true);
    for (int i = 0; i < 2; ++i) {
        Action drag;
        drag.track = View::kDragColor + i;
        AddHit(v.setting_color_rects_[i], true, View::Nav::DragSetting, drag, true);
    }
    y += 238;
}

void Painter::SettingsPage()
{
    Heading(L"Settings", 28);
    float panelW = std::min<float>(680.0f, (float)cw);

    const bool effects = !v.settings_.exclusiveActive;
    if (v.settings_.ownPlayer) {
        const wchar_t* const names[2] = {L"General", L"DSP"};
        for (int i = 0; i < 2; ++i) {
            RECT tab = Rc((float)x0 + i * 100.0f, (float)y, 92.0f, 32.0f);
            const bool chosen = v.settings_tab_ == i;
            Fill(F(tab), chosen ? t.text : Mix(t.surface, t.text, Hover(tab) ? 0.16 : 0.08), 6.0f);
            Text(names[i], 13.0f, true, chosen ? t.bg : t.text, F(tab), StringAlignmentCenter, StringAlignmentCenter);
            v.setting_tab_rects_[i] = tab;
            Action pick;
            pick.track = i;
            AddHit(tab, true, View::Nav::SettingsTab, pick, false);
        }
        y += 44;
    }
    const bool dsp = v.settings_.ownPlayer && v.settings_tab_ == 1;
    if (dsp) {
        SettingsSectionLabel(L"Volume");
        SettingToggleRow(L"Normalize volume",
                         effects ? L"Makes sure all songs play at the same volume" : L"Paused in exclusive mode",
                         v.settings_.levelling, effects,
                         View::Nav::ToggleLevelling, {Action::ChangeSound}, panelW);
        v.setting_dither_rect_ = SettingToggleRow(
            L"Dither", L"Exclusive mode on 16 or 24-bit, only when the sound was changed", v.settings_.dither, true,
            View::Nav::ToggleDither, {Action::ChangeSound}, panelW);
        SettingsSectionLabel(L"Equalizer");
        v.setting_equalizer_rect_ = SettingToggleRow(
            L"Equalizer", !effects ? L"Paused in exclusive mode" : L"Drag the points on the curve",
            v.settings_.equalizer, effects, View::Nav::ToggleEqualizer, {Action::ToggleEqualizer}, panelW);
        EqualizerCard(panelW, effects);
        return;
    }
    SettingsSectionLabel(L"Playback");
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
        drag.track = View::kDragFade;
        if (effects)
            AddHit(bar, true, View::Nav::DragSetting, drag, true);
        y += 56;
    }
    if (!v.settings_.ownPlayer)
        v.setting_equalizer_rect_ = SettingToggleRow(
            L"Equalizer", !effects ? L"Paused in exclusive mode" : L"Use player equalizer settings",
            v.settings_.equalizer, effects, View::Nav::ToggleEqualizer, {Action::ToggleEqualizer}, panelW);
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
        drag.track = View::kDragSync;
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
    y += 10;
    SettingsSectionLabel(L"Colors");
    ColorCard(panelW);
}
