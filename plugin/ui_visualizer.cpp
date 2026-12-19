#include "ui_painter.h"

using namespace ui_detail;
using namespace Gdiplus;

bool View::SetSpectrum(const Spectrum& levels, double seconds)
{
    bool moving = false;
    // The numbers below were set for 30 updates a second: scale them by how long it really was
    const float steps = (float)std::clamp(seconds * 30.0, 0.1, 6.0);
    // The loudest recent level, forgotten over a couple of seconds: the small bars are scaled so it reaches the top
    spectrum_peak_ = std::max(*std::max_element(levels.begin(), levels.end()), spectrum_peak_ * std::pow(0.995f, steps));
    const float settle = 1.0f - std::pow(0.9f, steps);  // how fast "what a band has been sitting at" follows it
    for (size_t i = 0; i < levels.size(); ++i) {
        float next = std::max(levels[i], spectrum_[i] - 0.05f * steps);
        spectrum_[i] = next;
        spectrum_avg_[i] += (next - spectrum_avg_[i]) * settle;
        spectrum_band_peak_[i] = std::max(levels[i], spectrum_band_peak_[i] * std::pow(0.995f, steps));
        spectrum_caps_[i] = std::max(next, spectrum_caps_[i] - 0.015f * steps);
        moving = moving || spectrum_caps_[i] > 0.0f;
    }
    return moving;
}

uint32_t* View::PictureBuffer(int& width, int& height)
{
    const RECT& rc = spectrum_rects_[2];
    if (page_ != Page::Visualizer || IsRectEmpty(&rc))
        return nullptr;
    // as big as it is shown, up to 1080 rows
    height = std::min<int>(rc.bottom - rc.top, 1080);
    width = std::max(16, std::min(4096, (int)((rc.right - rc.left) * (long long)height / (rc.bottom - rc.top))));
    if (width != picture_width_ || height != picture_height_) {
        picture_width_ = width;
        picture_height_ = height;
        picture_.assign((size_t)width * height, 0);
    }
    return picture_.data();
}

// A tunnel of rings that stays where it is and turns very slowly. The sound moves the blocks: the far rings follow the
// bass, the middle ones the middle of the sound and the near ones the top, and each block of a ring follows its own band,
// so a block grows inwards when its band is loud. Nothing may flash: the colours stay deep and drift slowly, and only sizes
// change with the sound.
void View::DrawTunnel()
{
    int width = 0, height = 0;
    uint32_t* picture = PictureBuffer(width, height);
    if (!picture)
        return;
    const ULONGLONG now = clock();
    beat_ += std::min<ULONGLONG>(now - beat_tick_, 100) / 1000.0;  // seconds, for the slow turn
    beat_tick_ = now;
    const double drift = beat_ * 0.05;

    // the picture's rows are bottom first, so the stride runs backwards from the last row in memory
    Bitmap canvas(width, height, -width * 4, PixelFormat32bppRGB, (BYTE*)(picture + (size_t)width * (height - 1)));
    Graphics g(&canvas);
    g.Clear(Color(0, 0, 0));
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetPixelOffsetMode(PixelOffsetModeHalf);

    const double pi = 3.14159265358979, middleX = width * 0.5, middleY = height * 0.5;
    const double reach = std::min(width, height) * 0.5;  // the nearest ring fills the height, no more
    const int rings = 16, sides = 6;
    for (int i = rings - 1; i >= 0; --i) {  // far ones first
        const double away = i + 1;
        const double radius = reach / away;
        const double turn = (i % 2 ? -drift : drift) + i * 0.19;  // neighbours turn the other way
        // far rings: the bass, middle rings: the middle of the sound, near rings: the top
        const int lowest = i >= 7 ? 0 : (i >= 3 ? 8 : 20), count = i >= 7 ? 8 : (i >= 3 ? 12 : 12);
        const double light = std::min(1.0, (rings - away) / (rings * 0.7)) * std::min(1.0, away * 0.8);
        const double hue = std::fmod(3.0 + i * 0.2 + drift * 0.6, 6.0);
        auto part = [&](double shift) {
            const double k = std::fmod(shift + hue, 6.0);
            return (BYTE)(200 * (1.0 - 0.8 * std::max(0.0, std::min(std::min(k, 4.0 - k), 1.0))));
        };
        const BYTE red = part(5), green = part(3), blue = part(1);
        SolidBrush fill(Color((BYTE)(255 * light), red, green, blue));
        Pen glow(Color((BYTE)(60 * light), red, green, blue), (REAL)(radius * 0.045));
        glow.SetLineJoin(LineJoinRound);
        auto corner = [&](double side, double distance) {
            const double angle = turn + side * 2 * pi / sides;
            return PointF((REAL)(middleX + std::cos(angle) * distance), (REAL)(middleY + std::sin(angle) * distance));
        };
        auto along = [](PointF a, PointF b, REAL t) { return PointF(a.X + (b.X - a.X) * t, a.Y + (b.Y - a.Y) * t); };
        for (int side = 0; side < sides; ++side) {
            const float level = BandLevel(lowest + (side * count / sides + i * 2) % count);
            // the block grows inwards with its band, but never past the next ring: far rings are packed close, so at rest
            // their blocks are thin enough to stay apart, and they fill the gap only when their band is loud
            const double inner = 1.0 - std::min(0.11 + 0.25 * level, (0.4 + 0.5 * level) / (i + 2));
            const PointF outA = corner(side, radius), outB = corner(side + 1, radius);
            const PointF inA = corner(side, radius * inner), inB = corner(side + 1, radius * inner);
            // each block is a U with its opening towards the middle: the middle of its inner side is cut away
            auto at = [&](float t, float b) { return along(along(outA, outB, t), along(inA, inB, t), b); };
            const PointF block[] = {at(0.07f, 0), at(0.93f, 0), at(0.9f, 1), at(0.68f, 1),
                                    at(0.68f, 0.45f), at(0.32f, 0.45f), at(0.32f, 1), at(0.1f, 1)};
            g.DrawPolygon(&glow, block, 8);
            g.FillPolygon(&fill, block, 8);
        }
    }
}

// How loud a band is just now, 0..1, as the small bars show it: stretched so the loudest recent hit reaches the top, and a
// band that has just jumped above where it has been sitting gets its jump stressed.
// The stretch for bands [from, to): their own loudest recent hit is brought to the top, so the bass, which is always louder,
// does not tower over the middle and the top. Quiet noise is not blown up: at most x1.6, and more only when the music is loud
// somewhere.
float View::BandGain(int from, int to) const
{
    const float peak = *std::max_element(spectrum_band_peak_.begin() + from, spectrum_band_peak_.begin() + to);
    if (peak <= 0.0f)
        return 1.0f;
    const float room = 1.6f + 0.8f * std::clamp((spectrum_peak_ - 0.3f) / 0.3f, 0.0f, 1.0f);
    return std::min(room, std::max(1.0f, 0.95f / peak));
}

float View::BandLevel(int band) const
{
    const float gain = BandGain(band, band + 1);
    float shown = spectrum_[band];
    shown += 0.8f * std::max(0.0f, shown - spectrum_avg_[band]);
    return std::min(1.0f, gain * shown);
}

void View::DrawSpectrum(HDC dc, int which) const
{
    const RECT& rc = spectrum_rects_[which];
    if (IsRectEmpty(&rc))
        return;
    int width = rc.right - rc.left, height = rc.bottom - rc.top;
    if (which == 2) {
        if (picture_.empty())
            return;  // nothing has played yet: the black card stays
        BITMAPINFO info{};
        info.bmiHeader = {sizeof(BITMAPINFOHEADER), picture_width_, picture_height_, 1, 32, BI_RGB};  // rows bottom first
        SetStretchBltMode(dc, COLORONCOLOR);
        StretchDIBits(dc, rc.left, rc.top, width, height, 0, 0, picture_width_, picture_height_, picture_.data(), &info,
                      DIB_RGB_COLORS, SRCCOPY);
        return;
    }
    const int bars = 8, group = 4, gap = 2;
    HDC memory = CreateCompatibleDC(dc);
    HBITMAP bitmap = CreateCompatibleBitmap(dc, width, height);
    HGDIOBJ previous = SelectObject(memory, bitmap);
    auto fill = [&](const RECT& r, Rgb color) {
        SetDCBrushColor(memory, RGB(color.r, color.g, color.b));
        FillRect(memory, &r, (HBRUSH)GetStockObject(DC_BRUSH));
    };
    fill({0, 0, width, height}, theme.bg);
    // Music rarely drives a band to the top: stretch what each bar hears so its own loudest recent hit fills it
    for (int i = 0; i < bars; ++i) {
        const float gain = BandGain(i * group, (i + 1) * group);
        // A band that has just jumped above where it has been sitting gets its jump stressed, so kicks and snares stand out
        // from held notes and voices
        float shown = *std::max_element(spectrum_.begin() + i * group, spectrum_.begin() + (i + 1) * group);
        const float sitting = *std::max_element(spectrum_avg_.begin() + i * group, spectrum_avg_.begin() + (i + 1) * group);
        shown += 0.8f * std::max(0.0f, shown - sitting);
        float level = std::min(1.0f, gain * shown);
        int slot = which == 0 ? bars - 1 - i : i;  // the bass is towards the middle on both sides
        int left = slot * (width + gap) / bars, right = (slot + 1) * (width + gap) / bars - gap;
        int top = height - std::max(2, (int)(level * height));
        if (level > 0.0f)
            fill({left, top, right, height}, theme.bars);
        float cap = std::min(1.0f, gain * *std::max_element(spectrum_caps_.begin() + i * group, spectrum_caps_.begin() + (i + 1) * group));
        int capTop = height - (int)(cap * height);
        if (capTop < top - 1)
            fill({left, capTop, right, capTop + 1}, theme.text);
    }
    int saved = SaveDC(dc);
    ExcludeClipRect(dc, seek_thumb_rect_.left, seek_thumb_rect_.top, seek_thumb_rect_.right, seek_thumb_rect_.bottom);
    BitBlt(dc, rc.left, rc.top, width, height, memory, 0, 0, SRCCOPY);
    RestoreDC(dc, saved);
    SelectObject(memory, previous);
    DeleteObject(bitmap);
    DeleteDC(memory);
}

void View::PaintSpectrum(HDC dc) const
{
    if (Animating())
        return;  // a page is moving: the next full picture has them
    int saved = SaveDC(dc);
    // The bars keep moving under an open menu: draw around it and its shadow
    auto keep = [&](RECT r) {
        InflateRect(&r, 24, 24);
        ExcludeClipRect(dc, r.left, r.top, r.right, r.bottom);
    };
    if (menu_.open)
        keep(menu_.mainRect);
    if (menu_.open && menu_.submenuOpen)
        keep(menu_.subRect);
    if (sleep_menu_open_)
        keep(sleep_menu_rect_);
    for (int i = 0; i < 3; ++i)
        DrawSpectrum(dc, i);
    RestoreDC(dc, saved);
}

void Painter::VisualizerPage()
{
    RectF card((REAL)x0, (REAL)y, (REAL)cw, std::max(120.0f, (REAL)(v.main_.bottom - kPad - y)));
    Fill(card, Rgb{0, 0, 0}, 8.0f);
    if (!v.settings_.visualizer)
        Text(L"The visualizer is off. You can turn it on in Settings.", 14.0f, false, t.subtext, card, StringAlignmentCenter,
             StringAlignmentCenter);
    else {
        // The sync slider sits under the picture, so the timing can be set while watching it move
        const float strip = 44.0f, base = card.GetBottom() - strip;
        v.spectrum_rects_[2] = Rc(card.X + 8.0f, card.Y + 8.0f, card.Width - 16.0f, card.Height - 16.0f - strip);
        Text(L"Visualizer sync", 13.0f, true, t.text, RectF(card.X + 16.0f, base, 130.0f, strip), StringAlignmentNear,
             StringAlignmentCenter);
        const int ms = v.settings_.visualizerSync;
        Text((ms > 0 ? L"+" : L"") + std::to_wstring(ms) + L" ms", 13.0f, false, t.subtext,
             RectF(card.GetRight() - 80.0f, base, 64.0f, strip), StringAlignmentFar, StringAlignmentCenter);
        RECT bar = Rc(card.X + 160.0f, base + 12.0f, std::max(60.0f, card.Width - 260.0f), 20.0f);
        v.setting_sync_rect_ = bar;
        Slider(F(bar), (float)((ms + 60) / 180.0), true);
        Action drag;
        drag.track = View::kDragSync;
        AddHit(bar, true, View::Nav::DragSetting, drag, true);
    }
    y = v.main_.top;  // the page fills the panel and never scrolls
}
