#include "ui_painter.h"
#include "ui_icons.h"

using namespace ui_detail;
using namespace Gdiplus;

namespace {

std::wstring FormatSeekTime(double seconds)
{
    if (!std::isfinite(seconds) || seconds < 0.0)
        seconds = 0.0;
    int total = (int)std::floor(seconds);
    int hours = total / 3600;
    int mins = (total % 3600) / 60;
    int secs = total % 60;
    wchar_t buffer[24];
    if (hours > 0)
        swprintf(buffer, 24, L"%d:%02d:%02d", hours, mins, secs);
    else
        swprintf(buffer, 24, L"%d:%02d", mins, secs);
    return buffer;
}

}  // namespace

void Painter::DrawSlider(float left, float width, float cy, double fraction, Rgb fillColor, bool active, bool showThumb)
{
    float h = 4.0f;
    float top = cy - h * 0.5f;
    RectF track(left, top, width, h);
    Fill(track, Mix(t.surface2, t.text, 0.16), h * 0.5f);
    double frac = std::max(0.0, std::min(1.0, fraction));
    float fillW = (float)(width * frac);
    if (fillW > 0.5f)
        Fill(RectF(left, top, fillW, h), fillColor, h * 0.5f);
    if (showThumb && active) {
        float d = 12.0f;
        SolidBrush knob(Col(t.text));
        g.FillEllipse(&knob, left + fillW - d * 0.5f, cy - d * 0.5f, d, d);
    }
}

void Painter::SpeakerIcon(float cx, float cy, float volume, Rgb color)
{
    PointF body[6] = {
        PointF(cx - 6.5f, cy - 2.6f), PointF(cx - 3.2f, cy - 2.6f), PointF(cx + 0.8f, cy - 5.6f),
        PointF(cx + 0.8f, cy + 5.6f), PointF(cx - 3.2f, cy + 2.6f), PointF(cx - 6.5f, cy + 2.6f),
    };
    SolidBrush brush(Col(color));
    g.FillPolygon(&brush, body, 6);
    RoundPen pen(color, 22.0f);
    if (volume <= 0.01f) {
        g.DrawLine(&pen, cx + 3.2f, cy - 2.4f, cx + 7.2f, cy + 2.4f);
        g.DrawLine(&pen, cx + 7.2f, cy - 2.4f, cx + 3.2f, cy + 2.4f);
    } else {
        g.DrawArc(&pen, cx - 1.0f, cy - 3.6f, 6.4f, 7.2f, -52.0f, 104.0f);
        if (volume > 0.5f)
            g.DrawArc(&pen, cx - 1.5f, cy - 6.0f, 10.6f, 12.0f, -52.0f, 104.0f);
    }
}

void Painter::ShuffleIcon(float cx, float cy, Rgb color, bool smart)
{
    RoundPen pen(color, 22.0f);
    PointF up[4] = {PointF(cx - 6.5f, cy + 4.0f), PointF(cx - 2.6f, cy + 4.0f), PointF(cx + 2.6f, cy - 4.0f), PointF(cx + 6.2f, cy - 4.0f)};
    PointF down[4] = {PointF(cx - 6.5f, cy - 4.0f), PointF(cx - 2.6f, cy - 4.0f), PointF(cx + 2.6f, cy + 4.0f), PointF(cx + 6.2f, cy + 4.0f)};
    g.DrawLines(&pen, up, 4);
    g.DrawLines(&pen, down, 4);
    PointF upHead[3] = {PointF(cx + 3.8f, cy - 6.2f), PointF(cx + 6.5f, cy - 4.0f), PointF(cx + 3.8f, cy - 1.8f)};
    PointF downHead[3] = {PointF(cx + 3.8f, cy + 1.8f), PointF(cx + 6.5f, cy + 4.0f), PointF(cx + 3.8f, cy + 6.2f)};
    g.DrawLines(&pen, upHead, 3);
    g.DrawLines(&pen, downHead, 3);
    if (smart) {
        RoundPen plusPen(color, 20.0f);
        float px = cx + 8.5f, py = cy - 6.5f;
        g.DrawLine(&plusPen, px - 2.4f, py, px + 2.4f, py);
        g.DrawLine(&plusPen, px, py - 2.4f, px, py + 2.4f);
    }
}

void Painter::RepeatIcon(float cx, float cy, Rgb color)
{
    RoundPen pen(color, 22.0f);
    GraphicsPath topPath;
    topPath.AddLine(cx - 6.0f, cy - 0.5f, cx - 6.0f, cy - 2.0f);
    topPath.AddArc(cx - 6.0f, cy - 4.0f, 4.0f, 4.0f, 180.0f, 90.0f);
    topPath.AddLine(cx - 4.0f, cy - 4.0f, cx + 5.6f, cy - 4.0f);
    g.DrawPath(&pen, &topPath);
    PointF topHead[3] = {PointF(cx + 3.4f, cy - 6.2f), PointF(cx + 6.0f, cy - 4.0f), PointF(cx + 3.4f, cy - 1.8f)};
    g.DrawLines(&pen, topHead, 3);

    GraphicsPath botPath;
    botPath.AddLine(cx + 6.0f, cy + 0.5f, cx + 6.0f, cy + 2.0f);
    botPath.AddArc(cx + 2.0f, cy, 4.0f, 4.0f, 0.0f, 90.0f);
    botPath.AddLine(cx + 4.0f, cy + 4.0f, cx - 5.6f, cy + 4.0f);
    g.DrawPath(&pen, &botPath);
    PointF botHead[3] = {PointF(cx - 3.4f, cy + 1.8f), PointF(cx - 6.0f, cy + 4.0f), PointF(cx - 3.4f, cy + 6.2f)};
    g.DrawLines(&pen, botHead, 3);
}

void Painter::ConnectDevicesIcon(float cx, float cy, Rgb color, bool filled)
{
    RoundPen pen(color, 22.0f);
    GraphicsPath screen;
    RoundPath(screen, RectF(cx - 7.5f, cy - 5.2f, 9.2f, 7.2f), 1.4f);
    if (filled) {
        SolidBrush fill(Col(color));
        g.FillPath(&fill, &screen);
    } else {
        g.DrawPath(&pen, &screen);
    }
    g.DrawLine(&pen, cx - 2.9f, cy + 2.2f, cx - 2.9f, cy + 4.8f);
    g.DrawLine(&pen, cx - 5.2f, cy + 4.8f, cx - 0.6f, cy + 4.8f);
    GraphicsPath speaker;
    RoundPath(speaker, RectF(cx + 3.2f, cy - 4.2f, 4.8f, 9.2f), 1.3f);
    g.DrawPath(&pen, &speaker);
    SolidBrush cone(Col(color));
    g.FillEllipse(&cone, cx + 4.7f, cy + 1.0f, 1.8f, 1.8f);
}

void Painter::QueueIcon(float cx, float cy, Rgb color, bool filled)
{
    RoundPen pen(color, 22.0f);
    if (filled) {
        SolidBrush tri(Col(color));
        PointF pts[3] = {PointF(cx - 6.2f, cy - 6.0f), PointF(cx - 6.2f, cy - 1.5f), PointF(cx - 2.4f, cy - 3.75f)};
        g.FillPolygon(&tri, pts, 3);
        g.DrawLine(&pen, cx - 0.5f, cy - 3.8f, cx + 6.2f, cy - 3.8f);
        g.DrawLine(&pen, cx - 6.0f, cy + 0.5f, cx + 6.2f, cy + 0.5f);
        g.DrawLine(&pen, cx - 6.0f, cy + 4.8f, cx + 3.5f, cy + 4.8f);
    } else {
        g.DrawLine(&pen, cx - 6.0f, cy - 4.5f, cx + 6.0f, cy - 4.5f);
        g.DrawLine(&pen, cx - 6.0f, cy + 0.0f, cx + 6.0f, cy + 0.0f);
        g.DrawLine(&pen, cx - 6.0f, cy + 4.5f, cx + 3.0f, cy + 4.5f);
    }
}

void Painter::MicIcon(float cx, float cy, Rgb color, bool filled)
{
    RoundPen pen(color, 22.0f);
    GraphicsPath capsule;
    RoundPath(capsule, RectF(cx - 2.6f, cy - 6.8f, 5.2f, 8.6f), 2.6f);
    if (filled) {
        SolidBrush b(Col(color));
        g.FillPath(&b, &capsule);
    } else {
        g.DrawPath(&pen, &capsule);
    }
    g.DrawArc(&pen, cx - 5.2f, cy - 4.5f, 10.4f, 8.8f, 0.0f, 180.0f);
    g.DrawLine(&pen, cx, cy + 4.3f, cx, cy + 7.2f);
    g.DrawLine(&pen, cx - 3.0f, cy + 7.2f, cx + 3.0f, cy + 7.2f);
}

void Painter::NowPlayingViewIcon(float cx, float cy, Rgb color, bool active)
{
    RoundPen pen(color, 22.0f);
    GraphicsPath box;
    RoundPath(box, RectF(cx - 7.5f, cy - 5.5f, 15.0f, 11.0f), 2.0f);
    g.DrawPath(&pen, &box);
    if (active) {
        SolidBrush stripe(Col(color));
        g.FillRectangle(&stripe, cx + 1.8f, cy - 3.8f, 4.2f, 7.6f);
    } else {
        PlayGlyph(cx - 1.5f, cy, 7.5f, color);
    }
}

void Painter::MoonIcon(float cx, float cy, Rgb color, bool filled)
{
    GraphicsPath moon;
    moon.AddBezier(cx + 1.5f, cy - 6.5f, cx - 6.5f, cy - 5.5f, cx - 6.5f, cy + 5.5f, cx + 1.5f, cy + 6.5f);
    moon.AddBezier(cx + 1.5f, cy + 6.5f, cx + 4.5f, cy + 6.3f, cx + 6.2f, cy + 4.2f, cx + 6.0f, cy + 2.0f);
    moon.AddBezier(cx + 6.0f, cy + 2.0f, cx + 1.0f, cy + 3.0f, cx - 1.2f, cy - 1.5f, cx + 1.5f, cy - 6.5f);
    moon.CloseFigure();
    if (filled) {
        SolidBrush brush(Col(color));
        g.FillPath(&brush, &moon);
    } else {
        RoundPen pen(color, 22.0f);
        g.DrawPath(&pen, &moon);
    }
}

bool View::SetNowPlaying(const NowPlaying& state)
{
    NowPlaying before = now_;
    NowPlaying next = state;
    if (next.state < 0 || next.state > 2)
        next.state = 0;
    if (!std::isfinite(next.duration) || next.duration < 0.0)
        next.duration = 0.0;
    if (!std::isfinite(next.position) || next.position < 0.0)
        next.position = 0.0;
    if (next.duration > 0.0 && next.position > next.duration)
        next.position = next.duration;
    if (!std::isfinite(next.volume))
        next.volume = before.volume;
    next.volume = std::max(0.0f, std::min(1.0f, next.volume));
    if (dj_.enabled) {
        next.shuffle = false;
        next.shuffleMode = ShuffleMode::Off;
    } else if (next.shuffleMode != ShuffleMode::Off) {
        next.shuffle = true;
    } else if (next.shuffle) {
        next.shuffleMode = ShuffleMode::On;
    }

    if (drag_ == Drag::Seek) {
        if (next.path == before.path && next.duration > 0.0 && next.state != 0)
            next.position = std::min(before.position, next.duration);
        else
            drag_ = Drag::None;
    }
    if (drag_ == Drag::Volume)
        next.volume = before.volume;

    ULONGLONG now = clock();
    bool pathChanged = !EqualsIgnoreCase(before.path, next.path);
    int activeBefore = (lyrics_open() && !pathChanged) ? ActiveLyricLine(LiveLyricPosition()) : -1;

    now_ = next;
    lyrics_pos_tick_ = now;
    if (before.shuffleMode == ShuffleMode::Smart && next.shuffleMode != ShuffleMode::Smart) {
        ClearSmartPicks();
    } else if (next.shuffleMode == ShuffleMode::Smart && before.shuffleMode != ShuffleMode::Smart) {
        int target = playing_list_index_ >= 0 ? playing_list_index_ : (page_ == Page::Playlist ? list_ : -1);
        if (target >= 0 && target < (int)library.lists.size())
            RefreshSmartPicks(target);
    }
    if (pathChanged) {
        lyrics_ = {};
        lyrics_loaded_path_.clear();
        lyrics_has_ = false;
        lyrics_offset_ = LookupLyricOffset(now_.path);
        lyrics_manual_until_ = 0;
        lyrics_scroll_ = 0;
        lyrics_scroll_f_ = 0.0f;
        lyrics_scroll_target_ = 0;
        lyrics_scroll_anim_ = false;
        lyrics_layout_dirty_ = true;
        lyrics_snap_follow_ = true;
        lyrics_fade_init_ = false;
        lyrics_fade_anim_ = false;
        lyrics_fade_jumped_ = false;
        lyrics_fade_active_ = -2;
        lyrics_line_alpha_.clear();
        lyrics_line_from_.clear();
        lyrics_line_target_.clear();
        ++lyrics_version_;
        if (lyrics_open())
            EnsureLyricsLoaded(false);
    }
    if (lyrics_open() && lyrics_has_ && !lyrics_.plain && !lyrics_.lines.empty())
        StepLyricsFade(now);

    bool beforeHas = !before.path.empty() || !before.title.empty();
    bool afterHas = !next.path.empty() || !next.title.empty();
    if (beforeHas != afterHas || before.state != next.state || before.shuffle != next.shuffle ||
        before.shuffleMode != next.shuffleMode || before.repeat != next.repeat || before.repeatOne != next.repeatOne || before.levelNote != next.levelNote)
        return true;

    int volW = (volume_rect_.right > volume_rect_.left) ? (volume_rect_.right - volume_rect_.left) : 110;
    if ((int)std::lround(before.volume * volW) != (int)std::lround(next.volume * volW))
        return true;

    if (!afterHas)
        return pathChanged;

    if (before.path != next.path || before.title != next.title || before.artist != next.artist)
        return true;
    if (lyrics_open() && lyrics_has_ && !lyrics_.plain && !lyrics_.lines.empty()) {
        if (activeBefore != ActiveLyricLine(LiveLyricPosition()))
            return true;
    }
    if ((int)std::floor(before.duration) != (int)std::floor(next.duration))
        return true;
    if ((int)std::floor(before.position) != (int)std::floor(next.position))
        return true;
    if (next.duration > 0.0) {
        int seekW = (seek_rect_.right > seek_rect_.left) ? (seek_rect_.right - seek_rect_.left) : 350;
        int pxBefore = before.duration > 0.0 ? (int)std::lround((before.position / before.duration) * seekW) : 0;
        int pxAfter = (int)std::lround((next.position / next.duration) * seekW);
        if (pxBefore != pxAfter)
            return true;
    }
    return false;
}

void Painter::NowPlayingBar()
{
    RECT bar = v.now_bar_rect_;
    int barW = bar.right - bar.left;
    int barH = bar.bottom - bar.top;
    if (barW <= 40 || barH <= 20)
        return;

    // Drawn directly on the window Ink ground (no panel box or shadow).
    bool showStrip = v.ShowOutputStrip() && barH >= kNowBarHeight + kOutputStripHeight;
    int controlsH = showStrip ? (barH - kOutputStripHeight) : barH;
    float barTop = (float)bar.top;
    const int rightIconsW = 232;
    const int minVolumeW = 56;
    const int rightGap = 16;
    const int edge = 8;
    int midpoint = bar.left + barW / 2;
    int maxCenterRight = bar.right - edge - rightIconsW - minVolumeW - rightGap;
    int centerW = std::min(std::clamp(barW * 38 / 100, 240, 440), std::max(240, 2 * (maxCenterRight - midpoint)));
    int cx = std::min(midpoint, maxCenterRight - (centerW + 1) / 2);
    int centerLeft = cx - centerW / 2;
    int centerRight = centerLeft + centerW;

    bool hasTrack = !v.now_.path.empty() || !v.now_.title.empty();
    float coverSize = 56.0f;
    float coverX = (float)bar.left + 8.0f;
    float coverY = barTop + (controlsH - coverSize) * 0.5f;
    float textLeft = coverX + coverSize + 12.0f;
    float zoneRight = (float)(centerLeft - 16);
    float zoneW = std::max(0.0f, zoneRight - textLeft);

    if (hasTrack) {
        std::wstring art = v.FindTrackArt(v.now_.path);
        std::wstring displayTitle = !v.now_.title.empty() ? v.now_.title : FileNameOf(v.now_.path);
        Cover(displayTitle, RectF(coverX, coverY, coverSize, coverSize), 4.0f,
              art.empty() ? std::vector<std::wstring>{} : std::vector<std::wstring>{art});

        const float heartHit = 32.0f;
        const float heartGap = 6.0f;
        bool canHeart = !v.now_.path.empty() && zoneW >= heartHit + 16.0f;
        float maxTextW = canHeart ? (zoneW - heartGap - heartHit) : zoneW;
        float titleW = Measure(displayTitle, 14.0f, true);
        float artistW = !v.now_.artist.empty() ? Measure(v.now_.artist, 12.0f, false) : 0.0f;
        float blockW = std::ceil(std::max(titleW, artistW)) + 2.0f;
        float textW = canHeart ? std::min(maxTextW, blockW) : maxTextW;

        if (maxTextW > 10.0f && textW > 0.0f) {
            if (!v.now_.artist.empty()) {
                Text(displayTitle, 14.0f, true, t.text, RectF(textLeft, barTop + 18.0f, textW, 22.0f), StringAlignmentNear,
                     StringAlignmentCenter);
                Text(v.now_.artist, 12.0f, false, t.subtext, RectF(textLeft, barTop + 40.0f, textW, 18.0f), StringAlignmentNear,
                     StringAlignmentCenter);
            } else {
                Text(displayTitle, 14.0f, true, t.text, RectF(textLeft, barTop + 20.0f, textW, 40.0f), StringAlignmentNear,
                     StringAlignmentCenter);
            }
        }
        if (canHeart) {
            float heartLeft = textLeft + (maxTextW > 10.0f && textW > 0.0f ? textW + heartGap : 0.0f);
            float heartCy = barTop + (float)controlsH * 0.5f;
            RECT heartRc = Rc(heartLeft, heartCy - heartHit * 0.5f, heartHit, heartHit);
            v.heart_btn_rect_ = heartRc;
            bool hover = Hover(heartRc);
            bool liked = v.IsLiked(v.now_.path);
            Rgb col = liked ? t.accent : (hover ? t.text : t.subtext);
            Heart((heartRc.left + heartRc.right) * 0.5f, (heartRc.top + heartRc.bottom) * 0.5f, 16.0f, col, liked);
            AddHit(heartRc, true, View::Nav::ToggleBarLike, {}, false);
        }
    } else {
        RectF emptyCover(coverX, coverY, coverSize, coverSize);
        Fill(emptyCover, t.surface2, 4.0f);
        if (zoneW > 10.0f) {
            Text(L"Nothing playing", 13.0f, false, t.subtext, RectF(textLeft, barTop, zoneW, (REAL)controlsH), StringAlignmentNear,
                 StringAlignmentCenter);
        }
    }

    int btnCy = bar.top + 25;
    RECT playRc = Rc((float)cx - 17.0f, (float)btnCy - 17.0f, 34.0f, 34.0f);
    RECT prevRc = Rc((float)playRc.left - 14.0f - 32.0f, (float)btnCy - 16.0f, 32.0f, 32.0f);
    RECT shuffleRc = Rc((float)prevRc.left - 12.0f - 32.0f, (float)btnCy - 16.0f, 32.0f, 32.0f);
    RECT nextRc = Rc((float)playRc.right + 14.0f, (float)btnCy - 16.0f, 32.0f, 32.0f);
    RECT repeatRc = Rc((float)nextRc.right + 12.0f, (float)btnCy - 16.0f, 32.0f, 32.0f);
    v.shuffle_rect_ = shuffleRc;
    v.prev_rect_ = prevRc;
    v.play_rect_ = playRc;
    v.next_rect_ = nextRc;
    v.repeat_rect_ = repeatRc;

    {
        bool disabled = v.dj_.enabled;
        bool hover = !disabled && Hover(shuffleRc);
        bool smart = !disabled && (v.now_.shuffleMode == ShuffleMode::Smart);
        bool shufOn = !disabled && (v.now_.shuffleMode != ShuffleMode::Off);
        Rgb col = disabled ? Mix(t.bg, t.subtext, 0.42)
                           : (shufOn ? t.accent : (hover ? t.text : t.subtext));
        float scx = (shuffleRc.left + shuffleRc.right) * 0.5f;
        float scy = (shuffleRc.top + shuffleRc.bottom) * 0.5f;
        ShuffleIcon(scx, scy, col, smart);
        if (shufOn) {
            SolidBrush dot(Col(t.accent));
            g.FillEllipse(&dot, scx - 1.5f, scy + 9.0f, 3.0f, 3.0f);
        }
        if (!disabled)
            AddHit(shuffleRc, true, View::Nav::ToggleShuffle, {Action::ToggleShuffle, (int)v.now_.shuffleMode}, false);
    }

    {
        bool hover = Hover(prevRc);
        Rgb col = hover ? t.text : t.subtext;
        SolidBrush brush(Col(col));
        float px = (prevRc.left + prevRc.right) * 0.5f, py = (prevRc.top + prevRc.bottom) * 0.5f;
        g.FillRectangle(&brush, px - 5.5f, py - 5.5f, 1.8f, 11.0f);
        PointF tri[3] = {PointF(px + 5.0f, py - 5.5f), PointF(px + 5.0f, py + 5.5f), PointF(px - 3.0f, py)};
        g.FillPolygon(&brush, tri, 3);
        AddHit(prevRc, false, View::Nav::Home, {Action::Previous}, false);
    }

    PlayButton(F(playRc), Hover(playRc), v.now_.state == 2, true);
    AddHit(playRc, false, View::Nav::Home, {Action::TogglePlay}, false);

    {
        bool hover = Hover(nextRc);
        Rgb col = hover ? t.text : t.subtext;
        SolidBrush brush(Col(col));
        float nx = (nextRc.left + nextRc.right) * 0.5f, ny = (nextRc.top + nextRc.bottom) * 0.5f;
        PointF tri[3] = {PointF(nx - 5.0f, ny - 5.5f), PointF(nx - 5.0f, ny + 5.5f), PointF(nx + 3.0f, ny)};
        g.FillPolygon(&brush, tri, 3);
        g.FillRectangle(&brush, nx + 3.7f, ny - 5.5f, 1.8f, 11.0f);
        AddHit(nextRc, false, View::Nav::Home, {Action::Next}, false);
    }

    {
        bool hover = Hover(repeatRc);
        Rgb col = v.now_.repeat ? t.accent : (hover ? t.text : t.subtext);
        float rcx = (repeatRc.left + repeatRc.right) * 0.5f;
        float rcy = (repeatRc.top + repeatRc.bottom) * 0.5f;
        RepeatIcon(rcx, rcy, col);
        if (v.now_.repeatOne) {  // a small 1 inside the arrows
            RoundPen one(col, 18.0f);
            PointF digit[3] = {PointF(rcx - 1.3f, rcy - 1.0f), PointF(rcx + 0.5f, rcy - 2.2f), PointF(rcx + 0.5f, rcy + 2.2f)};
            g.DrawLines(&one, digit, 3);
        }
        if (v.now_.repeat) {
            SolidBrush dot(Col(t.accent));
            g.FillEllipse(&dot, rcx - 1.5f, rcy + 9.0f, 3.0f, 3.0f);
        }
        AddHit(repeatRc, true, View::Nav::ToggleRepeat, {Action::ToggleRepeat}, false);
    }

    int seekCy = bar.top + 60;
    int timeW = 44;
    int timeGap = 8;
    int seekLeft = centerLeft + timeW + timeGap;
    int seekRight = centerRight - timeW - timeGap;
    std::wstring elapsedStr = hasTrack ? FormatSeekTime(v.now_.position) : L"--:--";
    std::wstring totalStr = (hasTrack && v.now_.duration > 0.0) ? FormatSeekTime(v.now_.duration) : L"--:--";
    Text(elapsedStr, 11.5f, false, t.subtext, RectF((REAL)centerLeft, (REAL)(seekCy - 9), (REAL)timeW, 18.0f),
         StringAlignmentFar, StringAlignmentCenter);
    Text(totalStr, 11.5f, false, t.subtext, RectF((REAL)(centerRight - timeW), (REAL)(seekCy - 9), (REAL)timeW, 18.0f),
         StringAlignmentNear, StringAlignmentCenter);

    if (seekRight > seekLeft + 20) {
        RECT seekRc{seekLeft, seekCy - 9, seekRight, seekCy + 9};
        v.seek_rect_ = seekRc;
        bool canSeek = hasTrack && v.now_.duration > 0.0;
        bool seekActive = (v.drag_ == View::Drag::Seek) || (canSeek && Hover(seekRc));
        double frac = canSeek ? std::max(0.0, std::min(1.0, v.now_.position / v.now_.duration)) : 0.0;
        DrawSlider((float)seekLeft, (float)(seekRight - seekLeft), (float)seekCy, frac, t.accent, seekActive, canSeek);
        if (canSeek)
            AddHit(seekRc, true, View::Nav::Seek, {Action::Seek}, false);
        // Under the seek bar: what volume levelling does to this song, and plain "Scrobbling" while plays are going to
        // ListenBrainz (clicking that turns it off). With both, they sit on either side of the middle.
        const bool scrobbling = hasTrack && v.scrobble.connected && v.scrobble.on;
        const bool levelling = hasTrack && !v.now_.levelNote.empty();
        const float noteW = (float)(seekRight - seekLeft), noteY = (float)seekCy + 9.0f;
        if (levelling)
            Text(v.now_.levelNote.c_str(), 10.0f, false, t.subtext,
                 RectF((REAL)seekLeft, noteY, scrobbling ? noteW / 2 - 6 : noteW, 10.0f),
                 scrobbling ? StringAlignmentFar : StringAlignmentCenter, StringAlignmentCenter);
        if (scrobbling) {
            RECT note = levelling ? Rc(seekLeft + noteW / 2 + 6, noteY, noteW / 2 - 6, 10.0f)
                                  : Rc((float)seekLeft, noteY, noteW, 10.0f);
            const bool hover = Hover(note);
            Text(L"Scrobbling", 10.0f, false, hover ? t.text : t.subtext, F(note),
                 levelling ? StringAlignmentNear : StringAlignmentCenter, StringAlignmentCenter);
            v.scrobble_note_rect_ = note;
            AddHit(note, true, View::Nav::ScrobbleSetOn, {}, false);
        }
        // Bars of the sound stand on both ends of the seek bar only with the built-in player
        if (v.settings_.ownPlayer && v.settings_.visualizer) {
            const int w = 52, tall = seekLeft + w < shuffleRc.left ? 40 : 14;  // low where the buttons are above them
            v.spectrum_rects_[0] = {seekLeft + 2, seekCy - 2 - tall, seekLeft + 2 + w, seekCy - 2};
            v.spectrum_rects_[1] = {seekRight - 2 - w, seekCy - 2 - tall, seekRight - 2, seekCy - 2};
            int thumb = seekLeft + (int)((seekRight - seekLeft) * frac);
            if (canSeek && seekActive)
                v.seek_thumb_rect_ = {thumb - 7, seekCy - 7, thumb + 7, seekCy + 7};
        }
    }

    int availRight = (bar.right - edge) - (centerRight + rightGap);
    int volW = std::min(100, std::max(minVolumeW, availRight - rightIconsW));
    int volRight = bar.right - edge;
    int volLeft = volRight - volW;
    int volCy = bar.top + controlsH / 2;
    if (volLeft > centerRight + 32) {
        RECT volRc{volLeft, volCy - 10, volRight, volCy + 10};
        v.volume_rect_ = volRc;
        bool volActive = (v.drag_ == View::Drag::Volume) || Hover(volRc);

        RECT miniRc{volLeft - 62, volCy - 14, volLeft - 34, volCy + 14};
        RECT viewRc{miniRc.left - 34, volCy - 14, miniRc.left - 6, volCy + 14};
        RECT deviceRc{viewRc.left - 34, volCy - 14, viewRc.left - 6, volCy + 14};
        RECT queueRc{deviceRc.left - 34, volCy - 14, deviceRc.left - 6, volCy + 14};
        RECT lyricsRc{queueRc.left - 34, volCy - 14, queueRc.left - 6, volCy + 14};
        RECT sleepRc{lyricsRc.left - 34, volCy - 14, lyricsRc.left - 6, volCy + 14};

        auto drawIndicatorDot = [&](const RECT& rc, Rgb col) {
            SolidBrush dot(Col(col));
            g.FillEllipse(&dot, (rc.left + rc.right) * 0.5f - 1.5f, (REAL)rc.bottom + 1.0f, 3.0f, 3.0f);
        };

        if (sleepRc.left > centerRight + 4) {
            bool sleepOn = v.sleep_active();
            RECT hitRc = sleepOn
                             ? RECT{sleepRc.left, sleepRc.top, sleepRc.right, std::min((LONG)bar.bottom - 2, (LONG)sleepRc.bottom + 14)}
                             : sleepRc;
            v.sleep_btn_rect_ = hitRc;
            bool hover = Hover(hitRc);
            Rgb col = sleepOn ? t.accent : (v.sleep_menu_open_ || hover ? t.text : t.subtext);
            float mcy = sleepOn ? ((sleepRc.top + sleepRc.bottom) * 0.5f - 2.0f) : ((sleepRc.top + sleepRc.bottom) * 0.5f);
            MoonIcon((sleepRc.left + sleepRc.right) * 0.5f, mcy, col, sleepOn);
            if (sleepOn) {
                std::wstring rem = (v.sleep_.mode == SleepTimerState::Mode::EndOfTrack)
                                       ? L"End"
                                       : FormatSleepRemaining(v.sleep_, v.clock());
                Text(rem, 10.0f, true, t.accent,
                     RectF((REAL)sleepRc.left - 5.0f, (REAL)sleepRc.bottom - 2.0f, (REAL)(sleepRc.right - sleepRc.left) + 10.0f, 15.0f),
                     StringAlignmentCenter, StringAlignmentCenter);
            }
            AddHit(hitRc, true, View::Nav::ToggleSleepMenu, {}, false);
        }
        if (lyricsRc.left > centerRight + 4) {
            v.lyrics_btn_rect_ = lyricsRc;
            bool hover = Hover(lyricsRc);
            bool active = v.lyrics_open();
            Rgb col = active ? t.accent : (hover ? t.text : t.subtext);
            MicIcon((lyricsRc.left + lyricsRc.right) * 0.5f, (lyricsRc.top + lyricsRc.bottom) * 0.5f, col, active);
            if (active)
                drawIndicatorDot(lyricsRc, t.accent);
            AddHit(lyricsRc, true, View::Nav::ToggleLyrics, {Action::ToggleLyrics}, false);
        }
        if (queueRc.left > centerRight + 4) {
            v.queue_btn_rect_ = queueRc;
            bool hover = Hover(queueRc);
            bool active = !v.lyrics_open() && v.queue_open();
            Rgb col = active ? t.accent : (hover ? t.text : t.subtext);
            QueueIcon((queueRc.left + queueRc.right) * 0.5f, (queueRc.top + queueRc.bottom) * 0.5f, col, active);
            if (active)
                drawIndicatorDot(queueRc, t.accent);
            AddHit(queueRc, true, View::Nav::ToggleQueue, {Action::ToggleQueue}, false);
        }
        if (deviceRc.left > centerRight + 4) {
            v.device_btn_rect_ = deviceRc;
            bool hover = Hover(deviceRc);
            bool connectVisible = !v.lyrics_open() && v.connect_open();
            bool active = connectVisible || showStrip;
            Rgb col = active ? t.accent : (hover ? t.text : t.subtext);
            ConnectDevicesIcon((deviceRc.left + deviceRc.right) * 0.5f, (deviceRc.top + deviceRc.bottom) * 0.5f, col,
                               connectVisible);
            if (active)
                drawIndicatorDot(deviceRc, t.accent);
            AddHit(deviceRc, true, View::Nav::ToggleConnectPanel, {}, false);
        }
        if (viewRc.left > centerRight + 4) {
            v.now_view_btn_rect_ = viewRc;
            bool hover = Hover(viewRc);
            bool active = !v.lyrics_open() && v.now_view_open();
            Rgb col = active ? t.accent : (hover ? t.text : t.subtext);
            NowPlayingViewIcon((viewRc.left + viewRc.right) * 0.5f, (viewRc.top + viewRc.bottom) * 0.5f, col, active);
            if (active)
                drawIndicatorDot(viewRc, t.accent);
            AddHit(viewRc, true, View::Nav::ToggleNowView, {Action::ToggleNowView}, false);
        }
        PanelIcon(miniRc, Hover(miniRc), kArrowsOutSimple);
        AddHit(miniRc, true, View::Nav::OpenMiniPlayer, {}, false);
        SpeakerIcon((float)volLeft - 18.0f, (float)volCy, v.now_.volume, volActive ? t.text : t.subtext);
        DrawSlider((float)volLeft, (float)volW, (float)volCy, v.now_.volume, volActive ? t.accent : t.text, volActive, true);
        AddHit(volRc, true, View::Nav::SetVolume, {Action::SetVolume}, false);
        if (Hover(miniRc)) {
            const std::wstring label = L"Open Mini-Player";
            float tooltipWidth = Measure(label, 13.0f, false) + 18.0f;
            RectF tooltip((REAL)miniRc.right - tooltipWidth, (REAL)bar.top - 30.0f, tooltipWidth, 26.0f);
            Fill(tooltip, t.surface2, 6.0f);
            Text(label, 13.0f, false, t.text, tooltip, StringAlignmentCenter, StringAlignmentCenter);
        }
    }

    if (showStrip) {
        RECT stripRc{bar.left, bar.bottom - kOutputStripHeight, bar.right, bar.bottom};
        v.output_strip_rect_ = stripRc;
        bool stripHover = Hover(stripRc);
        Rgb stripBg = stripHover ? Mix(t.accent, t.text, 0.12) : t.accent;
        Fill(F(stripRc), stripBg, 6.0f);
        std::wstring stripText = v.output_strip_text();
        float maxTextW = std::max(20.0f, (float)barW - 56.0f);
        float textDrawW = std::min(maxTextW, Measure(stripText, 12.0f, true));
        float textStart = (float)bar.right - 14.0f - textDrawW;
        float stripCy = stripRc.top + kOutputStripHeight * 0.5f;
        DeviceTypeIcon(textStart - 11.0f, stripCy, 13.0f, IsHeadphonesOutput(v.current_output_), t.accentText, true);
        Text(stripText, 12.0f, true, t.accentText,
             RectF(textStart, (REAL)stripRc.top, textDrawW + 4.0f, (REAL)kOutputStripHeight),
             StringAlignmentNear, StringAlignmentCenter);
        AddHit(stripRc, true, View::Nav::ToggleConnectPanel, {}, false);
    }
}

void Painter::PhosphorIcon(RECT button, float size, Rgb color, const IconOutline& outline)
{
    GraphicsPath path(FillModeAlternate);
    for (const auto& contour : outline)
        path.AddPolygon(contour.begin(), (int)contour.size());
    Matrix transform(size / 256.0f, 0, 0, size / 256.0f,
                     (button.left + button.right - size) * 0.5f, (button.top + button.bottom - size) * 0.5f);
    path.Transform(&transform);
    SolidBrush brush(Col(color));
    g.FillPath(&brush, &path);
}

void Painter::PanelIcon(RECT button, bool hover, const IconOutline& outline)
{
    if (hover)
        Fill(F(button), Mix(t.surface2, t.text, 0.10), 14.0f);
    PhosphorIcon(button, 18.0f, hover ? t.text : t.subtext, outline);
}

void Painter::MiniPlayer(POINT mouse)
{
    g.Clear(Col(t.surface));
    RectF cover(12.0f, 12.0f, 84.0f, 84.0f);
    Fill(cover, t.surface2, 6.0f);
    std::wstring art = v.FindTrackArt(v.now_.path);
    if (!art.empty()) {
        GraphicsPath clip;
        RoundPath(clip, cover, 6.0f);
        GraphicsState state = g.Save();
        g.SetClip(&clip);
        DrawArts({art}, cover);
        g.Restore(state);
    }

    std::wstring title = v.now_.title.empty() ? FileNameOf(v.now_.path) : v.now_.title;
    Text(title.empty() ? L"Nothing playing" : title, 15.5f, true, t.text, RectF(108, 12, 198, 22));
    Text(v.now_.artist, 13.0f, false, t.subtext, RectF(108, 34, 198, 20));
    PanelIcon(kMiniRestore, PtInRect(&kMiniRestore, mouse) != 0, kArrowsInSimple);
    PhosphorIcon(kMiniPrevious, 18.0f, PtInRect(&kMiniPrevious, mouse) ? t.text : t.subtext, kSkipBackFill);
    PhosphorIcon(kMiniPlay, 40.0f, PtInRect(&kMiniPlay, mouse) ? Mix(t.text, {255, 255, 255}, 0.22) : t.text,
                 v.now_.state == 2 ? kPauseCircleFill : kPlayCircleFill);
    PhosphorIcon(kMiniNext, 18.0f, PtInRect(&kMiniNext, mouse) ? t.text : t.subtext, kSkipForwardFill);

    bool canSeek = v.now_.duration > 0;
    double fraction = canSeek ? v.now_.position / v.now_.duration : 0.0;
    DrawSlider((float)kMiniSeek.left, (float)(kMiniSeek.right - kMiniSeek.left), 99.0f, fraction, t.accent,
               canSeek && PtInRect(&kMiniSeek, mouse), canSeek);
}
